/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef STREAM_MEM_POOL_HPP
#define STREAM_MEM_POOL_HPP

#include "common/enum_log.hpp"
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>
#include <mutex>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <atomic>

#include "base.hpp"
#include "device.hpp"
#include "driver/ascend_hal_base.h"
#include "runtime/rt_inner_mem.h"
#include "model.hpp"
#include "stream.hpp"
#include "event.hpp"
#include "stream_state_callback_manager.hpp"
#include "event_state_callback_manager.hpp"
#include <functional>
#include <utility>

namespace cce {

namespace runtime {
constexpr uint64_t DEVICE_POOL_MIN_BLOCK_SIZE = (2UL << 20); // 2 MB
constexpr uint64_t DEVICE_POOL_ALIGN_SIZE = (2UL << 20);     // 2 MB
constexpr uint32_t APP_MODE_ID = 33U;
constexpr size_t HASH_GOLDEN_RATIO = 0x9E3779B9UL;
constexpr size_t BYTES_PER_MB = 1024U * 1024U;
constexpr int32_t INVALID_STREAM_ID = -1;
constexpr int32_t INVALID_SEQ_ID = -1;
enum class SegmentState : uint8_t {
    FREE = 0,
    CACHED = 1,
    BUSY = 2,
};

struct Segment {
    Segment(uint64_t base, uint64_t size);
    Segment(uint64_t base, uint64_t size, Segment* prev, Segment* next);
    Segment* SplitLeft(uint64_t splitedSize, bool mustSplit = false);
    void MergeLeft();

    uint64_t basePtr;
    uint64_t segsize;
    Segment* prev;
    Segment* next;
    int32_t streamId;
    int32_t graphId;
    int32_t eventId;
    uint64_t seqId;
    SegmentState state;
};

struct SegmentComparator {
    bool operator()(const Segment* a, const Segment* b) const
    {
        if (a->segsize != b->segsize) {
            return a->segsize < b->segsize;
        }
        return a->basePtr < b->basePtr;
    }
};

struct PairHash {
    size_t operator()(const std::pair<int32_t, int32_t>& p) const
    {
        const size_t h1 = std::hash<int32_t>()(p.first);
        const size_t h2 = std::hash<int32_t>()(p.second);
        return h1 ^ (h2 + HASH_GOLDEN_RATIO + (h1 << 6U) + (h1 >> 2U));
    }
};

enum class AicpuOpType : uint8_t {
    MALLOC = 0,
    FREE = 1,
    INVALID = 0xFFU,
};

enum class SomaAicpuSubCmd : uint8_t {
    MALLOC = 2,
    FREE = 4,
};

struct AicpuPoolCtxArgs {
    uint64_t size;
    uint64_t va;
    uint64_t mempoolId;
    uint32_t deviceId;
    int32_t memAsyncOpType; // Malloc(0) Free(1)
    int32_t memAsyncSubCMD; // Distinguish between Malloc reuse strategies and Free explicit/implicit reuse methods
};

struct PoolDependencyFea {
    uint32_t singleDependencies = 1;   // Reuse in a single Stream
    uint32_t eventDependencies = 0;    // Reuse between streams with event
    uint32_t internalDependencies = 0; // Reuse between streams, alloc must wait until free
    uint32_t opportunistic = 0;        // Reuse between streams, failed when free not executed before alloc
    uint64_t waterMark = 0;
};

enum class ReuseFlag : int32_t {
    REUSE_FLAG_STANDARD = 0,
    REUSE_FLAG_INTERNAL = 1,
    REUSE_FLAG_NONE = 2,
    REUSE_FLAG_INVALID = 0XFFFF,
};
RT_ENUM_LOG_DECLARE(ReuseFlagToString, ReuseFlag)

enum class SomaAsyncConfigType : int32_t {
    SOMA_ASYNC_CONFIG_MALLOC = 0,
    SOMA_ASYNC_CONFIG_FREE = 1,
    SOMA_ASYNC_CONFIG_INTERNAL = 2,
};

class SegmentManager {
public:
    SegmentManager(Segment* seg, uint32_t deviceId, bool canDelete);
    ~SegmentManager();
    rtError_t SegmentAlloc(Segment*& ret, uint64_t size, int32_t streamId, ReuseFlag& flag);
    rtError_t SegmentFree(uint64_t ptr, bool forceFree = false);
    static Segment* CreateSegment(uint64_t base, uint64_t size);
    static Segment* CreateSegment(uint64_t base, uint64_t size, Segment* next, Segment* prev);
    static void DeleteSegment(Segment*& segment);
    uint64_t MemPoolId() const { return RtPtrToValue(this); }
    uint64_t PoolSegAddr() const { return base_; }
    uint64_t PoolSize() const { return static_cast<uint64_t>(size_); }
    uint32_t DeviceId() const { return deviceId_; }
    uint64_t GetAllocSize(uint64_t ptr);
    int32_t GraphId() const { return graphId_; }
    bool CanDelete() const { return canDelete_; }
    rtError_t GetAttribute(rtMemPoolAttr attr, void* value);
    void GetUsage(uint64_t& usedSize, uint64_t& reservedSize);
    rtError_t SetAttribute(rtMemPoolAttr attr, const void* value);
    Segment* SingleStreamReuse(size_t size, const int32_t streamId, ReuseFlag& flag) const;
    Segment* StreamInternalReuse(size_t size, const int32_t streamId, bool reuseType, ReuseFlag& flag) const;
    Segment* StreamEventReuse(size_t size, const int32_t streamId, ReuseFlag& flag) const;
    Segment* TryToReuse(size_t size, const int32_t streamId, PoolDependencyFea& state, ReuseFlag& flag) const;
    rtError_t TrimTo(const uint64_t achievedReserved, const std::vector<mem_pool_trim_item_t>& items);
    rtError_t TrimToReserved(const uint64_t reservedTarget);
    rtError_t CollectTrimCandidates(
        const uint64_t minBytesToKeep, std::vector<mem_pool_trim_item_t>& items,
        const std::unordered_set<uint64_t>& excludedVas = std::unordered_set<uint64_t>());
    void CancelTrim();
    void SetInitialSegment(Segment* seg);

private:
    void MergeIntoCachedSegs(Segment*& seg);
    bool CheckMergeRules(const Segment* segLeft, const Segment* segRight) const;
    Segment* AllocFromFreeSegs(uint64_t size);
    void MergeIntoFreeSegs(Segment*& seg);
    void TrimCachedSegs(const std::vector<mem_pool_trim_item_t>& items);
    rtError_t TrimCachedSegsTo(const uint64_t reservedTarget);

    std::mutex mutex_;
    std::unordered_map<uint64_t, Segment*> allocedMap_;
    std::set<Segment*, SegmentComparator> cachedSegs_;
    std::set<Segment*, SegmentComparator> freeSegs_;
    std::unordered_set<Segment*> trimmingSegs_; // Cached segments submitted to the driver, must not be modified.

    PoolDependencyFea state_;
    Segment* tail_;
    uint64_t base_;
    uint64_t size_;
    uint64_t busySize_;    // allocated
    uint64_t reserveSize_; // allocated + cached
    uint64_t maxBusySize_;
    uint64_t maxReservedSize_;
    uint32_t deviceId_;
    int32_t graphId_;
    bool canDelete_;
    bool isIPCPool_;
};

struct SegmentManagerComparator {
    bool operator()(const SegmentManager* a, const SegmentManager* b) const
    {
        return a->PoolSegAddr() < b->PoolSegAddr();
    }
};

class PoolRegistry {
public:
    static PoolRegistry& Instance()
    {
        std::call_once(initFlag_, []() { poolRegistry_ = new PoolRegistry(); });
        return *poolRegistry_;
    }

    static void DestroyPoolRegistry();
    rtError_t Init();
    ~PoolRegistry();
    static rtError_t InitializeMemPool(SegmentManager* mgr, uint64_t va, uint64_t size);
    void RegisterMemPool(SegmentManager* mgr);
    rtError_t CheckRemoveMemPool(SegmentManager* memPool);
    static SegmentManager* CreateManager(Segment* seg, uint32_t deviceId, bool canDeleteOutsideDestruction);
    static void DeleteManager(SegmentManager*& manager);
    rtError_t RemoveMemPool(SegmentManager* memPool, std::shared_ptr<SegmentManager>& owned);
    std::shared_ptr<SegmentManager> QueryMemPool(SegmentManager* p);
    std::unordered_map<std::pair<int32_t, int32_t>, uint64_t, PairHash> GetSequenceMap() const;
    std::unordered_map<int32_t, uint64_t> GetStreamSeqId() const;
    void UpdateSeqMap(const int32_t streamId, const int32_t eventId);
    void UpdateEventMap(const int32_t streamId, const int32_t eventId);
    void RemoveFromEventMap(const int32_t eventId);
    void RemoveSeqMap(rtStream_t stm);
    static void StreamStateCallback(rtStream_t stm, rtStreamState type, void* args);
    static void EventStateCallbackWrapper(Stream* stream, Event* event, EventStatePeriod period, void* args);
    rtError_t RegisterSomaCallBack();
    bool InMemPoolRegion(uint64_t ptr);
    std::shared_ptr<SegmentManager> FindMemPoolByPtr(uint64_t ptr);
    std::unordered_set<std::shared_ptr<SegmentManager>> EnumerateMemPools(bool includeGraphPool);

private:
    PoolRegistry() = default;
    PoolRegistry(const PoolRegistry&) = delete;
    PoolRegistry& operator=(const PoolRegistry&) = delete;

    mutable std::mutex mutex_;
    std::set<SegmentManager*, SegmentManagerComparator> entries_;
    bool initialized_ = false;
    std::unordered_map<SegmentManager*, std::shared_ptr<SegmentManager>> poolOwnership_;
    std::unordered_map<int32_t, std::pair<int32_t, uint64_t>> eventsMap_;
    std::unordered_map<std::pair<int32_t, int32_t>, uint64_t, PairHash> sequenceMap_;
    std::unordered_map<int32_t, uint64_t> streamSeqId_;
    static PoolRegistry* poolRegistry_;
    static std::once_flag initFlag_;
};

} // namespace runtime
} // namespace cce
#endif // STREAM_MEM_POOL_HPP