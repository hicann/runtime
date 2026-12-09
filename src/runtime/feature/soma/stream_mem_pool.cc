/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "event_state_callback_manager.hpp"
#include "runtime/base.h"
#include "common/internal_error_define.hpp"
#include "stream_mem_pool.hpp"
#include "npu_driver.hpp"
#include <algorithm>
#include "enum_desc.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

void PoolRegistry::DestroyPoolRegistry()
{
    if (poolRegistry_ != nullptr) {
        delete poolRegistry_;
        poolRegistry_ = nullptr;
    }
}

std::once_flag PoolRegistry::initFlag_;
PoolRegistry* PoolRegistry::poolRegistry_ = nullptr;

Segment::Segment(uint64_t base, uint64_t size)
    : basePtr(base),
      segsize(size),
      prev(nullptr),
      next(nullptr),
      streamId(INVALID_STREAM_ID),
      graphId(MODEL_ID_INVALID),
      eventId(INVALID_EVENT_ID),
      seqId(INVALID_SEQ_ID),
      state(SegmentState::FREE)
{}

Segment::Segment(uint64_t base, uint64_t size, Segment* prev, Segment* next)
    : basePtr(base),
      segsize(size),
      prev(prev),
      next(next),
      streamId(INVALID_STREAM_ID),
      graphId(MODEL_ID_INVALID),
      eventId(INVALID_EVENT_ID),
      seqId(INVALID_SEQ_ID),
      state(SegmentState::FREE)
{}

Segment* Segment::SplitLeft(uint64_t splitedSize, bool mustSplit)
{
    if (splitedSize > segsize) {
        return nullptr;
    } else if (splitedSize == segsize && !mustSplit) {
        return this;
    } else {
        auto splitedSeg = SegmentManager::CreateSegment(basePtr, splitedSize, prev, this);
        COND_RETURN_ERROR(splitedSeg == nullptr, nullptr, "Failed to allocate New Segment: Host out of memory.");
        splitedSeg->eventId = eventId;
        splitedSeg->streamId = streamId;
        splitedSeg->seqId = seqId;
        if (prev != nullptr) {
            prev->next = splitedSeg;
        }
        prev = splitedSeg;
        segsize -= splitedSize;
        basePtr = basePtr + static_cast<uintptr_t>(splitedSize);
        return splitedSeg;
    }
}

void Segment::MergeLeft()
{
    Segment* old_prev = prev;
    basePtr = prev->basePtr;
    segsize += prev->segsize;
    prev = prev->prev;
    if (prev != nullptr) {
        prev->next = this;
    }
    delete old_prev;
}

SegmentManager::SegmentManager(Segment* seg, uint32_t deviceId, bool canDelete)
    : tail_(seg),
      base_(0U),
      size_(0U),
      busySize_(0U),
      reserveSize_(0U),
      maxBusySize_(0U),
      maxReservedSize_(0U),
      deviceId_(deviceId),
      graphId_(MODEL_ID_INVALID),
      canDelete_(canDelete),
      isIPCPool_(false)
{
    if (seg == nullptr) {
        RT_LOG(
            RT_LOG_WARNING, "The mempool is being initialized using an empty segment, memPoolID=%#" PRIx64,
            MemPoolId());
    } else {
        base_ = seg->basePtr;
        size_ = seg->segsize;
        seg->state = SegmentState::FREE;
        (void)freeSegs_.insert(seg);
    }
}

Segment* SegmentManager::CreateSegment(uint64_t base, uint64_t size) { return new (std::nothrow) Segment(base, size); }

Segment* SegmentManager::CreateSegment(uint64_t base, uint64_t size, Segment* next, Segment* prev)
{
    return new (std::nothrow) Segment(base, size, next, prev);
}

void SegmentManager::DeleteSegment(Segment*& segment)
{
    delete segment;
    segment = nullptr;
}

SegmentManager::~SegmentManager()
{
    RT_LOG(RT_LOG_DEBUG, "SegmentManager destroy.");
    std::lock_guard<std::mutex> lock(mutex_);

    if (tail_ == nullptr) {
        return;
    }
    Segment* it = tail_->prev;
    while (tail_->basePtr != base_) {
        RT_LOG(RT_LOG_DEBUG, "tail=%#" PRIx64 ".", tail_->basePtr);
        tail_->prev = it->prev;
        tail_->basePtr = it->basePtr;
        delete it;
        it = tail_->prev;
    }
    if (it != nullptr) {
        it->next = tail_;
    }
    delete tail_;
}

Segment* SegmentManager::TryToReuse(
    size_t size, const int32_t streamId, PoolDependencyFea& state, ReuseFlag& flag) const
{
    Segment* reuseSeg = nullptr;
    if (state.singleDependencies != 0) {
        reuseSeg = SingleStreamReuse(size, streamId, flag);
        if (reuseSeg != nullptr) {
            return reuseSeg;
        }
    }
    if (state.eventDependencies != 0) {
        reuseSeg = StreamEventReuse(size, streamId, flag);
        if (reuseSeg != nullptr) {
            return reuseSeg;
        }
    }
    if (state.opportunistic != 0) {
        reuseSeg = StreamInternalReuse(size, streamId, true, flag);
        if (reuseSeg != nullptr) {
            return reuseSeg;
        }
    }
    if (state.internalDependencies != 0) {
        reuseSeg = StreamInternalReuse(size, streamId, false, flag);
        if (reuseSeg != nullptr) {
            return reuseSeg;
        }
    }
    return reuseSeg;
}

rtError_t SegmentManager::SegmentAlloc(Segment*& ret, uint64_t size, int32_t streamId, ReuseFlag& flag)
{
    RT_LOG(RT_LOG_DEBUG, "Allocating segment, size=%#" PRIx64 " bytes, streamId=%d.", size, streamId);
    COND_RETURN_ERROR(
        tail_ == nullptr, RT_ERROR_MEM_POOL_ALLOC, "Segment not properly initialized, memPoolID=%#" PRIx64 ".",
        MemPoolId());

    COND_RETURN_AND_MSG_OUTER(
        isIPCPool_, RT_ERROR_POOL_UNSUPPORTED, ErrorCode::EE1016, "Allocate memory from memory pool",
        "The IPC memory pool does not support this operation");

    std::lock_guard<std::mutex> lock(mutex_);
    Segment* reuseSegment = TryToReuse(size, streamId, state_, flag);
    if (reuseSegment == nullptr) {
        ret = AllocFromFreeSegs(size);
        COND_RETURN_ERROR(
            ret == nullptr, RT_ERROR_MEM_POOL_ALLOC, "Unable to alloc segments(size=%#" PRIx64 ") from free segments.",
            size);

        ret->state = SegmentState::BUSY;
        ret->streamId = streamId;
        (void)allocedMap_.insert(std::make_pair(ret->basePtr, ret));
        reserveSize_ += size;
        maxReservedSize_ = std::max(maxReservedSize_, reserveSize_);
    } else {
        RT_LOG(
            RT_LOG_DEBUG,
            "Allocating new segment from cached segments, size=%#" PRIx64 " bytes, cached block size=%#" PRIx64
            " bytes.",
            size, reuseSegment->segsize);
        (void)cachedSegs_.erase(reuseSegment);
        ret = reuseSegment->SplitLeft(size);
        COND_RETURN_ERROR(
            ret == nullptr, RT_ERROR_MEM_POOL_ALLOC,
            "Unable to alloc segments(size=%#" PRIx64 ") from segment(size=%#" PRIx64 ").", size,
            reuseSegment->segsize);
        ret->streamId = streamId;
        ret->seqId = PoolRegistry::Instance().GetStreamSeqId()[streamId];
        RT_LOG(RT_LOG_DEBUG, "Update reused segment streamId to %d, seqId to %lu.", streamId, ret->seqId);
        ret->state = SegmentState::BUSY;
        (void)allocedMap_.insert(std::make_pair(ret->basePtr, ret));
        if (reuseSegment->basePtr != ret->basePtr) {
            (void)cachedSegs_.insert(reuseSegment);
        }
    }
    busySize_ += size;
    maxBusySize_ = std::max(maxBusySize_, busySize_);
    return RT_ERROR_NONE;
}

rtError_t SegmentManager::SegmentFree(uint64_t ptr, bool forceFree)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = allocedMap_.find(ptr);
    COND_RETURN_ERROR(
        it == allocedMap_.end(), RT_ERROR_POOL_PTR_NOTFOUND, "Unable to free ptr=%#" PRIx64 " from memPoolId=%#" PRIx64,
        ptr, MemPoolId());
    Segment* seg = it->second;
    if ((busySize_ < seg->segsize) || (forceFree && (reserveSize_ < seg->segsize))) {
        RT_LOG(
            RT_LOG_ERROR,
            "Invalid pool counters on free, busy=%" PRIu64 ", reserved=%" PRIu64 ", segment=%" PRIu64
            ", memPoolId=%#" PRIx64 ", ptr=%#" PRIx64 ".",
            busySize_, reserveSize_, seg->segsize, MemPoolId(), ptr);
        return RT_ERROR_POOL_OP_INVALID;
    }
    RT_LOG(RT_LOG_DEBUG, "Free segment ptr=%#" PRIx64 " size=%#" PRIx64 " bytes.", seg->basePtr, seg->segsize);
    (void)allocedMap_.erase(it);
    busySize_ -= seg->segsize;
    if (forceFree) {
        reserveSize_ -= seg->segsize;
        seg->state = SegmentState::FREE;
        MergeIntoFreeSegs(seg);
    } else {
        seg->seqId = PoolRegistry::Instance().GetStreamSeqId()[seg->streamId];
        seg->state = SegmentState::CACHED;
        MergeIntoCachedSegs(seg);
    }
    return RT_ERROR_NONE;
}

uint64_t SegmentManager::GetAllocSize(uint64_t ptr)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = allocedMap_.find(ptr);
    return (it != allocedMap_.end()) ? it->second->segsize : 0UL;
}

void SegmentManager::MergeIntoCachedSegs(Segment*& seg)
{
    RT_LOG(
        RT_LOG_DEBUG, "Merging segment into cachedSegs ptr=%#" PRIx64 " size=%" PRIu64 " bytes.", seg->basePtr,
        seg->segsize);
    while ((seg->basePtr != base_) && (seg->prev != nullptr) && (seg->prev->state == SegmentState::CACHED) &&
           (trimmingSegs_.count(seg->prev) == 0U) && CheckMergeRules(seg->prev, seg)) {
        (void)cachedSegs_.erase(seg->prev);
        seg->MergeLeft();
    }

    while ((seg->next != nullptr) && (seg->next->state == SegmentState::CACHED) &&
           (trimmingSegs_.count(seg->next) == 0U) && CheckMergeRules(seg, seg->next)) {
        (void)cachedSegs_.erase(seg->next);
        seg = seg->next;
        seg->MergeLeft();
    }
    RT_LOG(
        RT_LOG_DEBUG, "After merging segment seg, ptr=%#" PRIx64 " size=%" PRIu64 " bytes.", seg->basePtr,
        seg->segsize);
    (void)cachedSegs_.insert(seg);
}

Segment* SegmentManager::SingleStreamReuse(size_t size, const int32_t streamId, ReuseFlag& flag) const
{
    RT_LOG(RT_LOG_DEBUG, "Find segment by single stream reuse, size=%zu, streamId=%d.", size, streamId);
    Segment* curStmSeg = nullptr;

    auto it = std::lower_bound(cachedSegs_.begin(), cachedSegs_.end(), size, [](const Segment* seg, size_t targetSize) {
        return seg->segsize < targetSize;
    });

    for (; it != cachedSegs_.end(); ++it) {
        Segment* segment = *it;
        if ((segment->streamId == streamId) && (trimmingSegs_.count(segment) == 0U)) {
            curStmSeg = segment;
            break;
        }
    }

    if (curStmSeg != nullptr) {
        flag = ReuseFlag::REUSE_FLAG_STANDARD;
        RT_LOG(
            RT_LOG_DEBUG, "Single stream reuse successfully, flag=" RT_ENUM_LOG_FORMAT("%d") ", segPtr=%#" PRIx64 ".",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)), curStmSeg->basePtr);
        return curStmSeg;
    }

    flag = ReuseFlag::REUSE_FLAG_NONE;
    RT_LOG(
        RT_LOG_DEBUG, "Single stream does not reuse any segment, flag=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)));
    return curStmSeg;
}

Segment* SegmentManager::StreamEventReuse(size_t size, const int32_t streamId, ReuseFlag& flag) const
{
    RT_LOG(RT_LOG_DEBUG, "Find segment by multiple stream event reuse, size=%zu, streamId=%d.", size, streamId);

    std::unordered_map<std::pair<int32_t, int32_t>, uint64_t, PairHash> sequenceMap =
        PoolRegistry::Instance().GetSequenceMap();
    Segment* eventStmSeg = nullptr;

    auto it = std::lower_bound(cachedSegs_.begin(), cachedSegs_.end(), size, [](const Segment* seg, size_t targetSize) {
        return seg->segsize < targetSize;
    });

    for (; it != cachedSegs_.end(); ++it) {
        Segment* segment = *it;
        if (trimmingSegs_.count(segment) != 0U) {
            continue;
        }
        auto mapIt = sequenceMap.find({streamId, segment->streamId});
        if (mapIt != sequenceMap.end() && mapIt->second >= segment->seqId) {
            eventStmSeg = segment;
            break;
        }
    }

    if (eventStmSeg != nullptr) {
        flag = ReuseFlag::REUSE_FLAG_STANDARD;
        RT_LOG(
            RT_LOG_DEBUG, "Stream event reuse successfully, flag=" RT_ENUM_LOG_FORMAT("%d") ", segPtr=%#" PRIx64 ".",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)), eventStmSeg->basePtr);
        return eventStmSeg;
    }

    flag = ReuseFlag::REUSE_FLAG_NONE;
    RT_LOG(
        RT_LOG_DEBUG, "Stream event does not reuse any segment, flag=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)));
    return eventStmSeg;
}

Segment* SegmentManager::StreamInternalReuse(size_t size, const int32_t streamId, bool reuseType, ReuseFlag& flag) const
{
    RT_LOG(RT_LOG_DEBUG, "Find segment by stream internal reuse, size=%zu, streamId=%d.", size, streamId);

    Segment* otherStmSeg = nullptr;

    auto it = std::lower_bound(cachedSegs_.begin(), cachedSegs_.end(), size, [](const Segment* seg, size_t targetSize) {
        return seg->segsize < targetSize;
    });
    for (; it != cachedSegs_.end(); ++it) {
        if (trimmingSegs_.count(*it) == 0U) {
            otherStmSeg = *it;
            break;
        }
    }

    if (otherStmSeg != nullptr) {
        flag = reuseType ? ReuseFlag::REUSE_FLAG_STANDARD : ReuseFlag::REUSE_FLAG_INTERNAL;
        RT_LOG(
            RT_LOG_DEBUG, "Stream internal reuse successfully, flag=" RT_ENUM_LOG_FORMAT("%d") ", segPtr=%#" PRIx64 ".",
            RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)), otherStmSeg->basePtr);
        return otherStmSeg;
    }

    flag = ReuseFlag::REUSE_FLAG_NONE;
    RT_LOG(
        RT_LOG_DEBUG, "Stream does not reuse any segment internally, flag=" RT_ENUM_LOG_FORMAT("%d") ".",
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(flag), ReuseFlagToString(flag)));
    return otherStmSeg;
}

bool SegmentManager::CheckMergeRules(const Segment* segLeft, const Segment* segRight) const
{
    return (segLeft->state == segRight->state) && (segLeft->streamId == segRight->streamId) &&
           (segLeft->graphId == segRight->graphId) && (segLeft->eventId == segRight->eventId) &&
           (segLeft->seqId == segRight->seqId);
}

Segment* SegmentManager::AllocFromFreeSegs(uint64_t size)
{
    RT_LOG(RT_LOG_DEBUG, "Allocating new segment from free segments, size=%" PRIu64 " bytes.", size);
    Segment reqSegs = Segment(0, size);
    auto fit = freeSegs_.lower_bound(&reqSegs);
    if (fit == freeSegs_.end()) {
        RT_LOG(RT_LOG_DEBUG, "Unable to alloc segments(size=%" PRIu64 " bytes) from free segments.", size);
        return nullptr;
    }

    Segment* seg = *fit;
    (void)freeSegs_.erase(fit);
    Segment* ret = seg->SplitLeft(size);
    if (ret == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Failed to allocate New Segment: Host out of memory.");
        (void)freeSegs_.insert(seg);
        return nullptr;
    }
    if (seg->basePtr != ret->basePtr) {
        (void)freeSegs_.insert(seg);
    }
    return ret;
}

void SegmentManager::MergeIntoFreeSegs(Segment*& seg)
{
    RT_LOG(
        RT_LOG_DEBUG, "Merging free segment basePtr=%#" PRIx64 " size=%" PRIu64 " bytes.", seg->basePtr, seg->segsize);

    while ((seg->basePtr != base_) && (seg->prev != nullptr) && (seg->prev->state == SegmentState::FREE)) {
        (void)freeSegs_.erase(seg->prev);
        seg->MergeLeft();
    }
    while ((seg != tail_) && (seg->next != nullptr) && (seg->next->state == SegmentState::FREE)) {
        (void)freeSegs_.erase(seg->next);
        seg = seg->next;
        seg->MergeLeft();
    }
    RT_LOG(
        RT_LOG_DEBUG, "After merging segment seg, ptr=%#" PRIx64 " size=%" PRIu64 " bytes.", seg->basePtr,
        seg->segsize);
    seg->state = SegmentState::FREE;
    (void)freeSegs_.insert(seg);
}

rtError_t SegmentManager::CollectTrimCandidates(
    const uint64_t minBytesToKeep, std::vector<mem_pool_trim_item_t>& items,
    const std::unordered_set<uint64_t>& excludedVas)
{
    std::lock_guard<std::mutex> lock(mutex_);
    items.clear();
    if (minBytesToKeep >= reserveSize_) {
        RT_LOG(RT_LOG_DEBUG, "No need to trim, reserved size=%lu, trim to size=%lu.", reserveSize_, minBytesToKeep);
        return RT_ERROR_NONE;
    }
    if (!trimmingSegs_.empty()) {
        RT_LOG(RT_LOG_DEBUG, "Another trim is in progress, skip this time, memPoolId=%#" PRIx64 ".", MemPoolId());
        return RT_ERROR_NONE;
    }
    // Collect just enough cached segments (largest first) to cover the requested reduction plus one extra
    // segment as a buffer, so that the cached segments not submitted to the driver stay reusable.
    const uint64_t needBytes = reserveSize_ - minBytesToKeep;
    uint64_t collectedBytes = 0;
    for (auto it = cachedSegs_.rbegin(); it != cachedSegs_.rend(); ++it) {
        Segment* const seg = *it;
        if (excludedVas.find(seg->basePtr) != excludedVas.end()) {
            // Already submitted and not released by the driver in this trim, do not retry it in later batches.
            continue;
        }
        mem_pool_trim_item_t item = {};
        item.va = seg->basePtr;
        item.size = seg->segsize;
        item.result = SOMA_TRIM_RESULT_SKIP_INVALID;
        items.push_back(item);
        (void)trimmingSegs_.insert(seg);
        collectedBytes += seg->segsize;
        if ((collectedBytes >= needBytes) && (items.size() > 1U)) {
            break;
        }
    }
    return RT_ERROR_NONE;
}

void SegmentManager::TrimCachedSegs(const std::vector<mem_pool_trim_item_t>& items)
{
    for (const auto& item : items) {
        Segment probe(item.va, item.size);
        auto it = cachedSegs_.find(&probe);
        if (it == cachedSegs_.end()) {
            continue; // The candidate is not a cached segment, keep it untouched.
        }
        Segment* seg = *it;
        (void)trimmingSegs_.erase(seg);
        if (item.result != SOMA_TRIM_RESULT_TRIM_SUCCESS) {
            continue; // SOMA_TRIM_RESULT_SKIP_IS_BUSY / SOMA_TRIM_RESULT_SKIP_INVALID: keep the segment.
        }
        // The driver has depopulated the whole segment, so release it as a whole on the host side.
        (void)cachedSegs_.erase(it);
        if (reserveSize_ >= seg->segsize) {
            reserveSize_ -= seg->segsize;
        } else {
            RT_LOG(
                RT_LOG_ERROR,
                "Reserved size=%" PRIu64 " is smaller than trimmed segment size=%" PRIu64 ", memPoolId=%#" PRIx64
                ", va=%#" PRIx64 ".",
                reserveSize_, seg->segsize, MemPoolId(), seg->basePtr);
        }
        MergeIntoFreeSegs(seg);
    }
    trimmingSegs_.clear();
}

void SegmentManager::CancelTrim()
{
    std::lock_guard<std::mutex> lock(mutex_);
    trimmingSegs_.clear();
}

void SegmentManager::SetInitialSegment(Segment* seg)
{
    std::lock_guard<std::mutex> lock(mutex_);
    COND_RETURN_VOID(seg == nullptr, "SetInitialSegment: seg is null.");
    tail_ = seg;
    base_ = seg->basePtr;
    size_ = seg->segsize;
    seg->state = SegmentState::FREE;
    (void)freeSegs_.insert(seg);
}

rtError_t SegmentManager::TrimTo(const uint64_t achievedReserved, const std::vector<mem_pool_trim_item_t>& items)
{
    std::lock_guard<std::mutex> lock(mutex_);
    RT_LOG(RT_LOG_DEBUG, "Trim reserved size from %lu to %lu.", reserveSize_, achievedReserved);
    if (achievedReserved > size_) {
        trimmingSegs_.clear();
        RT_LOG(RT_LOG_ERROR, "trimSize=%lu bytes exceeds poolSize=%lu bytes.", achievedReserved, size_);
        return RT_ERROR_POOL_OP_INVALID;
    }
    if (achievedReserved < busySize_) {
        RT_LOG(
            RT_LOG_WARNING,
            "Trim size is smaller than busy size, busy size=%lu, trim to size=%lu, continue reconciliation.", busySize_,
            achievedReserved);
    }

    TrimCachedSegs(items);
    return RT_ERROR_NONE;
}

rtError_t SegmentManager::TrimToReserved(const uint64_t reservedTarget)
{
    std::lock_guard<std::mutex> lock(mutex_);
    RT_LOG(RT_LOG_DEBUG, "Trim reserved size from %lu to %lu.", reserveSize_, reservedTarget);
    COND_RETURN_ERROR(
        reservedTarget > size_, RT_ERROR_POOL_OP_INVALID, "trimSize=%lu bytes exceeds poolSize=%lu bytes.",
        reservedTarget, size_);
    COND_RETURN_DEBUG(
        reservedTarget >= reserveSize_, RT_ERROR_NONE, "No need to trim, reserved size=%lu, trim to size=%lu.",
        reserveSize_, reservedTarget);
    COND_RETURN_ERROR(
        reservedTarget < busySize_, RT_ERROR_POOL_OP_INVALID,
        "Trim size is smaller than busy size, busy size=%lu, trim to size=%lu.", busySize_, reservedTarget);

    return TrimCachedSegsTo(reservedTarget);
}

rtError_t SegmentManager::TrimCachedSegsTo(const uint64_t reservedTarget)
{
    auto it = cachedSegs_.begin();
    while ((it != cachedSegs_.end()) && (reserveSize_ > reservedTarget)) {
        Segment* seg = *it;
        if (seg->segsize > (reserveSize_ - reservedTarget)) {
            (void)cachedSegs_.erase(seg);
            const uint64_t leftSize = reserveSize_ - reservedTarget;
            Segment* left = seg->SplitLeft(leftSize);
            (void)cachedSegs_.insert(seg);
            // SplitLeft keeps the segment untouched on allocation failure, so the reinserted entry stays valid.
            COND_RETURN_AND_MSG_OUTER(
                left == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, std::to_string(sizeof(Segment)).c_str(),
                "new");
            reserveSize_ -= leftSize;
            MergeIntoFreeSegs(left);
            break;
        }
        it = cachedSegs_.erase(it);
        reserveSize_ -= seg->segsize;
        MergeIntoFreeSegs(seg);
    }
    return RT_ERROR_NONE;
}

rtError_t SegmentManager::GetAttribute(rtMemPoolAttr attr, void* value)
{
    std::lock_guard<std::mutex> lock(mutex_);
    switch (attr) {
        case rtMemPoolReuseFollowEventDependencies:
            *static_cast<uint32_t*>(value) = state_.eventDependencies;
            break;
        case rtMemPoolReuseAllowOpportunistic:
            *static_cast<uint32_t*>(value) = state_.opportunistic;
            break;
        case rtMemPoolReuseAllowInternalDependencies:
            *static_cast<uint32_t*>(value) = state_.internalDependencies;
            break;
        case rtMemPoolAttrReleaseThreshold:
            *static_cast<uint64_t*>(value) = state_.waterMark;
            break;
        case rtMemPoolAttrReservedMemCurrent:
            *static_cast<uint64_t*>(value) = reserveSize_;
            break;
        case rtMemPoolAttrReservedMemHigh:
            *static_cast<uint64_t*>(value) = maxReservedSize_;
            break;
        case rtMemPoolAttrUsedMemCurrent:
            *static_cast<uint64_t*>(value) = busySize_;
            break;
        case rtMemPoolAttrUsedMemHigh:
            *static_cast<uint64_t*>(value) = maxBusySize_;
            break;
        default:
            RT_LOG(RT_LOG_ERROR, "GetAttribute failed, invalid attr=%s.", MemPoolAttrToString(attr).c_str());
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1003, "Getting a memory pool attribute", MemPoolAttrToString(attr), "attr",
                "rtMemPoolReuseFollowEventDependencies(1), rtMemPoolReuseAllowOpportunistic(2), "
                "rtMemPoolReuseAllowInternalDependencies(3), rtMemPoolAttrReleaseThreshold(4), "
                "rtMemPoolAttrReservedMemCurrent(5), rtMemPoolAttrReservedMemHigh(6), "
                "rtMemPoolAttrUsedMemCurrent(7), rtMemPoolAttrUsedMemHigh(8)");
            return RT_ERROR_POOL_PROP_INVALID;
    }
    return RT_ERROR_NONE;
}

void SegmentManager::GetUsage(uint64_t& usedSize, uint64_t& reservedSize)
{
    std::lock_guard<std::mutex> lock(mutex_);
    usedSize = busySize_;
    reservedSize = reserveSize_;
}

rtError_t SegmentManager::SetAttribute(rtMemPoolAttr attr, const void* value)
{
    std::lock_guard<std::mutex> lock(mutex_);
    uint64_t reset = 0U;

    COND_RETURN_AND_MSG_OUTER(
        isIPCPool_, RT_ERROR_POOL_UNSUPPORTED, ErrorCode::EE1016, "Setting a memory pool attribute",
        "Setting attributes of an IPC memory pool is not supported");

    switch (attr) {
        case rtMemPoolReuseFollowEventDependencies:
            state_.eventDependencies = (*static_cast<const uint32_t*>(value) == 0U ? 0U : 1U);
            RT_LOG(RT_LOG_DEBUG, "Set attribute eventDependencies, value=%u.", state_.eventDependencies);
            break;
        case rtMemPoolReuseAllowOpportunistic:
            state_.opportunistic = (*static_cast<const uint32_t*>(value) == 0U ? 0U : 1U);
            RT_LOG(RT_LOG_DEBUG, "Set attribute opportunistic, value=%u.", state_.opportunistic);
            break;
        case rtMemPoolReuseAllowInternalDependencies:
            state_.internalDependencies = (*static_cast<const uint32_t*>(value) == 0U ? 0U : 1U);
            RT_LOG(RT_LOG_DEBUG, "Set attribute internalDependencies, value=%u.", state_.internalDependencies);
            break;
        case rtMemPoolAttrReleaseThreshold:
            reset = *static_cast<const uint64_t*>(value);
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                reset > size_, RT_ERROR_POOL_PROP_INVALID, "Setting a memory pool attribute", reset, "value",
                RtFmtMsg(
                    "Not greater than pool size %" PRIu64 " bytes for attr=%s", size_,
                    MemPoolAttrToString(attr).c_str()));
            state_.waterMark = reset;
            RT_LOG(
                RT_LOG_DEBUG, "Set attribute releaseThreshold, value=%#" PRIx64 ".",
                *static_cast<const uint64_t*>(value));
            break;
        case rtMemPoolAttrReservedMemHigh:
            reset = *static_cast<const uint64_t*>(value);
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                reset != 0, RT_ERROR_POOL_PROP_INVALID, "Setting a memory pool attribute", reset, "value",
                RtFmtMsg("0 for attr=%s", MemPoolAttrToString(attr).c_str()));
            maxReservedSize_ = 0U;
            RT_LOG(RT_LOG_DEBUG, "Reset reservedMemHigh to 0 successfully.");
            break;
        case rtMemPoolAttrUsedMemHigh:
            reset = *static_cast<const uint64_t*>(value);
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                reset != 0, RT_ERROR_POOL_PROP_INVALID, "Setting a memory pool attribute", reset, "value",
                RtFmtMsg("0 for attr=%s", MemPoolAttrToString(attr).c_str()));
            maxBusySize_ = 0U;
            RT_LOG(RT_LOG_DEBUG, "Reset usedMemHigh to 0 successfully.");
            break;
        default:
            RT_LOG(RT_LOG_ERROR, "SetAttribute failed, invalid attr=%s.", MemPoolAttrToString(attr).c_str());
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1003, "Setting a memory pool attribute", MemPoolAttrToString(attr), "attr",
                "rtMemPoolReuseFollowEventDependencies(1), rtMemPoolReuseAllowOpportunistic(2), "
                "rtMemPoolReuseAllowInternalDependencies(3), rtMemPoolAttrReleaseThreshold(4), "
                "rtMemPoolAttrReservedMemHigh(6), rtMemPoolAttrUsedMemHigh(8)");
            return RT_ERROR_POOL_PROP_INVALID;
    }
    return RT_ERROR_NONE;
}

rtError_t PoolRegistry::Init()
{
    if (initialized_) {
        return RT_ERROR_NONE;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) {
        return RT_ERROR_NONE;
    }
    const rtError_t error = RegisterSomaCallBack();
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Soma Callback register failed, reCode=%#x.", error);
        return error;
    }
    initialized_ = true;
    return RT_ERROR_NONE;
}

PoolRegistry::~PoolRegistry() { RT_LOG(RT_LOG_EVENT, "SOMA PoolRegistry destructor."); }

SegmentManager* PoolRegistry::CreateManager(Segment* seg, uint32_t deviceId, bool canDeleteOutsideDestruction)
{
    return new (std::nothrow) SegmentManager(seg, deviceId, canDeleteOutsideDestruction);
}

void PoolRegistry::DeleteManager(SegmentManager*& manager)
{
    delete manager;
    manager = nullptr;
}

rtError_t PoolRegistry::InitializeMemPool(SegmentManager* mgr, uint64_t va, uint64_t size)
{
    Segment* seg = SegmentManager::CreateSegment(va, size, nullptr, nullptr);
    COND_RETURN_AND_MSG_OUTER(
        seg == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, std::to_string(sizeof(Segment)).c_str(), "new");
    mgr->SetInitialSegment(seg);
    return RT_ERROR_NONE;
}

void PoolRegistry::RegisterMemPool(SegmentManager* mgr)
{
    std::shared_ptr<SegmentManager> owned(mgr);
    std::lock_guard<std::mutex> lock(mutex_);
    (void)entries_.insert(mgr);
    (void)poolOwnership_.emplace(mgr, owned);
}

rtError_t PoolRegistry::CheckRemoveMemPool(SegmentManager* memPool)
{
    COND_RETURN_ERROR(memPool == nullptr, RT_ERROR_MEM_POOL_NULL, "Memory pool is nullptr.");
    COND_RETURN_ERROR(!initialized_, RT_ERROR_MEM_POOL_NULL, "PoolRegistry not initialized.");
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = poolOwnership_.find(memPool);
    COND_RETURN_ERROR(
        it == poolOwnership_.end(), RT_ERROR_POOL_PTR_NOTFOUND, "Failed to remove memPool, memPoolId=%#" PRIx64 ".",
        memPool->MemPoolId());
    COND_RETURN_ERROR(
        !it->second->CanDelete(), RT_ERROR_POOL_OP_INVALID, "Failed to destroy not deletable memPool(Id=%#" PRIx64 ").",
        memPool->MemPoolId());
    return RT_ERROR_NONE;
}

rtError_t PoolRegistry::RemoveMemPool(SegmentManager* memPool, std::shared_ptr<SegmentManager>& owned)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto ownIt = poolOwnership_.find(memPool);
        COND_RETURN_ERROR(
            ownIt == poolOwnership_.end(), RT_ERROR_POOL_PTR_NOTFOUND, "Failed to remove memPool, memPoolId=%p.",
            memPool);
        COND_RETURN_ERROR(
            !ownIt->second->CanDelete(), RT_ERROR_POOL_OP_INVALID,
            "Failed to destroy not deletable memPool(Id=%#" PRIx64 ").", ownIt->second->MemPoolId());

        (void)entries_.erase(memPool);
        owned = std::move(ownIt->second);
        (void)poolOwnership_.erase(ownIt);
    }
    return RT_ERROR_NONE;
}

std::shared_ptr<SegmentManager> PoolRegistry::QueryMemPool(SegmentManager* p)
{
    if (p == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = poolOwnership_.find(p);
    if (it == poolOwnership_.end()) {
        return nullptr;
    }
    return it->second;
}

bool PoolRegistry::InMemPoolRegion(uint64_t ptr)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (entries_.empty()) {
        return false;
    }
    auto it = std::upper_bound(entries_.begin(), entries_.end(), ptr, [](uint64_t p, const SegmentManager* mgr) {
        return p < mgr->PoolSegAddr();
    });
    if (it == entries_.begin()) {
        return false;
    }
    --it;
    return ptr < (*it)->PoolSegAddr() + (*it)->PoolSize();
}

std::shared_ptr<SegmentManager> PoolRegistry::FindMemPoolByPtr(uint64_t ptr)
{
    std::lock_guard<std::mutex> lock(mutex_);
    COND_RETURN_DEBUG(entries_.empty(), nullptr, "No memory pools created.");

    auto it =
        std::lower_bound(entries_.begin(), entries_.end(), ptr, [](const SegmentManager* memPool, const uint64_t p) {
            return memPool->PoolSegAddr() + memPool->PoolSize() <= p;
        });
    COND_RETURN_DEBUG(
        (it == entries_.end() || ptr < (*it)->PoolSegAddr()), nullptr,
        "Pointer %#" PRIx64 " not found in any memory pool range.", ptr);

    auto ownIt = poolOwnership_.find(*it);
    COND_RETURN_DEBUG(
        (ownIt == poolOwnership_.end()), nullptr, "entries_/poolOwnership_ inconsistency for pool %p.", *it);
    return ownIt->second;
}

std::unordered_set<std::shared_ptr<SegmentManager>> PoolRegistry::EnumerateMemPools(bool includeGraphPool)
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::unordered_set<std::shared_ptr<SegmentManager>> ret;
    ret.reserve(poolOwnership_.size());
    for (auto& [rawPtr, sharedPtr] : poolOwnership_) {
        if (includeGraphPool || rawPtr->GraphId() == MODEL_ID_INVALID) {
            (void)ret.insert(sharedPtr);
        }
    }
    return ret;
}

std::unordered_map<std::pair<int32_t, int32_t>, uint64_t, PairHash> PoolRegistry::GetSequenceMap() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return sequenceMap_;
}

std::unordered_map<int32_t, uint64_t> PoolRegistry::GetStreamSeqId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return streamSeqId_;
}

void PoolRegistry::UpdateSeqMap(const int32_t streamId, const int32_t eventId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = eventsMap_.find(eventId);
    if (it == eventsMap_.end()) {
        RT_LOG(RT_LOG_WARNING, "EventId=%d not found in eventsMap.", eventId);
        return;
    }
    std::pair<int32_t, uint64_t>& record = it->second;
    int32_t recordStreamId = record.first; // the stream that recorded this event
    uint64_t recordSeqId = record.second;  // the index of the event record in stream
    sequenceMap_[{streamId, recordStreamId}] = std::max(sequenceMap_[{streamId, recordStreamId}], recordSeqId);
}

void PoolRegistry::UpdateEventMap(const int32_t streamId, const int32_t eventId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    uint64_t seqId = streamSeqId_[streamId];
    eventsMap_[eventId] = {streamId, seqId};
    streamSeqId_[streamId] += 1UL; // update the number of event records on the stream
}

void PoolRegistry::RemoveFromEventMap(const int32_t eventId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    (void)eventsMap_.erase(eventId);
}

void PoolRegistry::RemoveSeqMap(rtStream_t stm)
{
    std::lock_guard<std::mutex> lock(mutex_);

    Stream* stream = nullptr;
    if (GetValidatedObject<Stream>(stm, stream) != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "RemoveSeqMap skip invalid stream handle.");
        return;
    }
    const int32_t streamId = stream->Id_();
    (void)streamSeqId_.erase(streamId);
    for (auto it = sequenceMap_.begin(); it != sequenceMap_.end();) {
        const auto& [streamId1, streamId2] = it->first;
        if (streamId1 == streamId || streamId2 == streamId) {
            it = sequenceMap_.erase(it);
        } else {
            ++it;
        }
    }
}

void PoolRegistry::StreamStateCallback(rtStream_t stm, rtStreamState type, void* args)
{
    UNUSED(args);
    if (type == RT_STREAM_STATE_DESTROY_PRE) {
        PoolRegistry::Instance().RemoveSeqMap(stm);
    }
}

void PoolRegistry::EventStateCallbackWrapper(Stream* stream, Event* event, EventStatePeriod period, void* args)
{
    RT_LOG(
        RT_LOG_DEBUG, "PoolRegistry event callback start, period " RT_ENUM_LOG_FORMAT("%u") ".",
        RT_ENUM_LOG_VALUE(static_cast<uint32_t>(period), EventStatePeriodToString(period)));
    UNUSED(args);

    COND_RETURN_VOID(event == nullptr, "PoolRegistry event callback event nullptr.");
    if (period == EventStatePeriod::EVENT_STATE_PERIOD_DESTROY) {
        PoolRegistry::Instance().RemoveFromEventMap(event->EventId_());
        return;
    }

    COND_RETURN_VOID(stream == nullptr, "PoolRegistry event callback stream nullptr.");
    if (period == EventStatePeriod::EVENT_STATE_PERIOD_RECORD) {
        PoolRegistry::Instance().UpdateEventMap(stream->Id_(), event->EventId_());
    } else if (period == EventStatePeriod::EVENT_STATE_PERIOD_WAIT) {
        PoolRegistry::Instance().UpdateSeqMap(stream->Id_(), event->EventId_());
    } else {
        RT_LOG(RT_LOG_ERROR, "EventStatePeriod period err, period=UNKNOWN(%u).", static_cast<uint32_t>(period));
    }
}

rtError_t PoolRegistry::RegisterSomaCallBack()
{
    rtError_t error = StreamStateCallbackManager::Instance().RegStreamStateCallback(
        "Inner#SomaStreamCallback", RtPtrToPtr<void*>(StreamStateCallback), nullptr,
        StreamStateCallback::RTS_STREAM_STATE_CALLBACK);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, RT_ERROR_POOL_OP_INVALID, "Soma stream state callback register failed, reCode=%#x.",
        error);
    error = EventStateCallbackManager::Instance().RegEventStateCallback(
        "Inner#SomaEventCallback", RtPtrToPtr<void*>(PoolRegistry::EventStateCallbackWrapper), nullptr,
        EventStateCallbackType::RT_EVENT_STATE_CALLBACK);
    COND_RETURN_ERROR(
        error != RT_ERROR_NONE, RT_ERROR_POOL_OP_INVALID, "Soma event state callback register failed, reCode=%#x.",
        error);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
