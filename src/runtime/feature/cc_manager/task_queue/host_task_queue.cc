/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "host_task_queue.h"

#include <chrono>
#include <cinttypes>
#include <mutex>
#include <unordered_map>

#include "common/cc_utils.h"
#include "device.hpp"
#include "driver.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"
#include "securec.h"

namespace cce {
namespace runtime {
namespace {
// Host 簿记独立存放，不能改变设备侧控制头布局。
struct BarTaskQueueMeta {
    void* devAddr;
    void* hostAddr;
    uint32_t deviceId;
    uint64_t totalSize;
    bool ubMirror;
};

struct UbQueueContext {
    BarTaskQueueMeta meta;
    Driver* driver;
};

struct QueueStorage {
    void* devAddr;
    void* hostAddr;
};

std::mutex g_barTaskQueueMetaMutex;
std::unordered_map<BarTaskQueue*, BarTaskQueueMeta> g_barTaskQueueMetas;

BarTaskQueueMeta* FindMeta(BarTaskQueue* queue)
{
    const auto iter = g_barTaskQueueMetas.find(queue);
    return (iter == g_barTaskQueueMetas.end()) ? nullptr : &(iter->second);
}

bool TryGetQueueMeta(BarTaskQueue* queue, BarTaskQueueMeta& meta)
{
    if (queue == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_barTaskQueueMetaMutex);
    const BarTaskQueueMeta* const found = FindMeta(queue);
    if (found == nullptr) {
        return false;
    }
    meta = *found;
    return true;
}

rtError_t GetUbQueueContext(BarTaskQueue* queue, UbQueueContext& ctx)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    {
        std::lock_guard<std::mutex> lock(g_barTaskQueueMetaMutex);
        const BarTaskQueueMeta* const found = FindMeta(queue);
        COND_RETURN_ERROR(found == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is not created.");
        if (!found->ubMirror) {
            return RT_ERROR_CONTINUE_EXECUTE;
        }
        ctx.meta = *found;
    }

    Device* const dev = Runtime::Instance()->GetDevice(ctx.meta.deviceId, 0U, false);
    COND_RETURN_ERROR(
        (dev == nullptr) || (dev->Driver_() == nullptr), RT_ERROR_DRV_NULL, "UB queue device is null, deviceId=%u.",
        ctx.meta.deviceId);
    ctx.driver = dev->Driver_();
    return RT_ERROR_NONE;
}

void InitQueueHeader(BarTaskQueue* const queue, const uint32_t depth, const uint32_t taskDescSize)
{
    queue->hostStatus = TaskQueueStatus::TASK_QUEUE_STATUS_WAITING;
    queue->deviceStatus = TaskQueueStatus::TASK_QUEUE_STATUS_WAITING;
    queue->complete = 0U;
    queue->head = 0U;
    queue->tail = 0U;
    queue->depth = depth;
    queue->taskDescSize = taskDescSize;
    queue->deviceErrCode = AICC_QUEUE_ERR_OK;
}

rtError_t AcquireQueueStorage(
    const Device* const device, const bool ubMirror, const uint64_t totalSize, QueueStorage& storage)
{
    const uint32_t deviceId = device->Id_();
    rtError_t ret = device->Driver_()->DevMemAllocWithBackupFlag(
        &storage.devAddr, totalSize, ubMirror ? RT_MEMORY_HBM : RT_MEMORY_P2P_HBM, deviceId,
        DevMemBackupType::SNAPSHOT_NO_BACKUP);
    COND_RETURN_ERROR_MSG_INNER(
        ret != RT_ERROR_NONE, ret, "Bar task queue alloc dev mem failed, size=%" PRIu64 ", deviceId=%u.", totalSize,
        deviceId);

    if (!ubMirror) {
        void* mappedAddr = nullptr;
        ret = device->Driver_()->PcieHostRegister(storage.devAddr, totalSize, deviceId, mappedAddr);
        if (ret != RT_ERROR_NONE) {
            (void)device->Driver_()->DevMemFree(storage.devAddr, deviceId);
            RT_LOG(RT_LOG_ERROR, "Bar task queue PcieHostRegister failed, deviceId=%u, ret=%#x.", deviceId, ret);
            return ret;
        }
        storage.hostAddr = (mappedAddr == nullptr) ? storage.devAddr : mappedAddr;
        return RT_ERROR_NONE;
    }

    ret = device->Driver_()->HostMemAlloc(&storage.hostAddr, totalSize, deviceId);
    if ((ret != RT_ERROR_NONE) || (storage.hostAddr == nullptr)) {
        (void)device->Driver_()->DevMemFree(storage.devAddr, deviceId);
        RT_LOG(RT_LOG_ERROR, "UB mirror queue alloc host shadow failed, ret=%#x.", ret);
        return (ret == RT_ERROR_NONE) ? RT_ERROR_MEMORY_ALLOCATION : ret;
    }
    return ret;
}

rtError_t ReleaseQueueStorage(const Device* const device, const bool ubMirror, const QueueStorage& storage)
{
    Driver* const driver = device->Driver_();
    const uint32_t deviceId = device->Id_();
    rtError_t ret = RT_ERROR_NONE;
    if (!ubMirror) {
        ret = driver->PcieHostUnRegister(storage.devAddr, deviceId);
    } else {
        ret = driver->HostMemFree(storage.hostAddr);
    }
    const rtError_t devFreeRet = driver->DevMemFree(storage.devAddr, deviceId);
    return (ret != RT_ERROR_NONE) ? ret : devFreeRet;
}

rtError_t WriteUbHostStatus(BarTaskQueue* const queue, const UbQueueContext& ctx, const TaskQueueStatus status)
{
    const uint32_t value = static_cast<uint32_t>(status);
    queue->hostStatus = status;
    return ctx.driver->MemCopySync(
        RtValueToPtr<void*>(RtPtrToValue(ctx.meta.devAddr) + offsetof(BarTaskQueue, hostStatus)), sizeof(uint32_t),
        &value, sizeof(uint32_t), RT_MEMCPY_HOST_TO_DEVICE);
}
} // namespace

rtError_t CreateBarTaskQueue(
    BarTaskQueue** queue, const Device* device, bool ubMirror, uint32_t depth, uint32_t taskDescSize)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue out ptr is null.");
    *queue = nullptr;
    COND_RETURN_ERROR(device == nullptr, RT_ERROR_DEVICE_NULL, "Bar task queue device is null.");
    COND_RETURN_ERROR(device->Driver_() == nullptr, RT_ERROR_DRV_NULL, "Bar task queue driver is null.");
    COND_RETURN_ERROR(
        (depth < BAR_TASK_QUEUE_MIN_DEPTH) || (taskDescSize == 0U) || ((taskDescSize % BAR_TASK_DESC_ALIGN) != 0U),
        RT_ERROR_INVALID_VALUE, "Invalid bar task queue param, depth=%u, taskDescSize=%u.", depth, taskDescSize);

    const uint64_t descBytes = static_cast<uint64_t>(depth) * static_cast<uint64_t>(taskDescSize);
    COND_RETURN_ERROR(
        descBytes > (UINT64_MAX - static_cast<uint64_t>(sizeof(BarTaskQueue))), RT_ERROR_INVALID_VALUE,
        "Bar task queue size overflow, depth=%u, taskDescSize=%u.", depth, taskDescSize);
    const uint64_t totalSize = static_cast<uint64_t>(sizeof(BarTaskQueue)) + descBytes;

    QueueStorage storage{};
    rtError_t ret = AcquireQueueStorage(device, ubMirror, totalSize, storage);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Bar task queue alloc storage failed, ret=%#x.", ret);

    (void)memset_s(storage.hostAddr, static_cast<size_t>(totalSize), 0, static_cast<size_t>(totalSize));
    BarTaskQueue* const barQueue = static_cast<BarTaskQueue*>(storage.hostAddr);
    // 清零及控制头写入必须先于设备开始读取。
    __sync_synchronize();
    InitQueueHeader(barQueue, depth, taskDescSize);
    if (ubMirror) {
        ret = device->Driver_()->MemCopySync(
            storage.devAddr, totalSize, storage.hostAddr, totalSize, RT_MEMCPY_HOST_TO_DEVICE);
        if (ret != RT_ERROR_NONE) {
            (void)ReleaseQueueStorage(device, ubMirror, storage);
            RT_LOG(RT_LOG_ERROR, "UB mirror queue initial DMA failed, ret=%#x.", ret);
            return ret;
        }
    }
    __sync_synchronize();

    {
        std::lock_guard<std::mutex> lock(g_barTaskQueueMetaMutex);
        g_barTaskQueueMetas[barQueue] =
            BarTaskQueueMeta{storage.devAddr, storage.hostAddr, device->Id_(), totalSize, ubMirror};
    }

    *queue = barQueue;
    RT_LOG(
        RT_LOG_INFO,
        "Create bar task queue success, queue=%p, deviceId=%u, depth=%u, taskDescSize=%u, size=%" PRIu64
        ", ubMirror=%s.",
        static_cast<void*>(barQueue), device->Id_(), depth, taskDescSize, totalSize,
        (ubMirror ? "UB_DMA_MIRROR" : "PCIE_BAR_DIRECT"));
    return RT_ERROR_NONE;
}

rtError_t ResetBarTaskQueue(BarTaskQueue* queue)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    const uint64_t descBytes = static_cast<uint64_t>(queue->depth) * static_cast<uint64_t>(queue->taskDescSize);
    if (descBytes > 0U) {
        (void)memset_s(queue->taskDescList, static_cast<size_t>(descBytes), 0, static_cast<size_t>(descBytes));
    }
    __sync_synchronize();
    InitQueueHeader(queue, queue->depth, queue->taskDescSize);
    __sync_synchronize();
    return RT_ERROR_NONE;
}

bool IsBarTaskQueueTerminated(const BarTaskQueue* queue)
{
    return (queue == nullptr) || (queue->hostStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED) ||
           (queue->deviceStatus == TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED);
}

rtError_t FreeBarTaskQueue(BarTaskQueue* queue, const Device* const device)
{
    COND_RETURN_ERROR(
        queue == nullptr, RT_ERROR_INVALID_VALUE, "Cannot free BAR task queue because the queue pointer is null.");
    COND_RETURN_ERROR(
        device == nullptr, RT_ERROR_DEVICE_NULL, "Cannot free BAR task queue because the device pointer is null.");
    Driver* const driver = device->Driver_();
    COND_RETURN_ERROR(
        driver == nullptr, RT_ERROR_DRV_NULL, "Cannot free BAR task queue because the device driver is null.");
    BarTaskQueueMeta meta{};
    {
        std::lock_guard<std::mutex> lock(g_barTaskQueueMetaMutex);
        const auto iter = g_barTaskQueueMetas.find(queue);
        COND_RETURN_ERROR(
            iter == g_barTaskQueueMetas.end(), RT_ERROR_INVALID_VALUE,
            "Cannot free BAR task queue because its registration was not found.");
        meta = iter->second;
        (void)g_barTaskQueueMetas.erase(iter);
    }

    // Reset 流程内不能等待 REF_UPDATING，否则会自等待。
    const rtError_t ret = ReleaseQueueStorage(device, meta.ubMirror, QueueStorage{meta.devAddr, meta.hostAddr});
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Bar task queue release failed, deviceId=%u, ret=%#x.", meta.deviceId, ret);
    } else {
        RT_LOG(
            RT_LOG_INFO, "Free bar task queue success, queue=%p, deviceId=%u, size=%" PRIu64 ".",
            static_cast<void*>(queue), meta.deviceId, meta.totalSize);
    }
    return ret;
}

rtError_t IsBarTaskQueueFull(BarTaskQueue* queue, bool* isFull)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(isFull == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue full flag out ptr is null.");
    COND_RETURN_ERROR(
        queue->depth < BAR_TASK_QUEUE_MIN_DEPTH, RT_ERROR_INVALID_VALUE, "Bar task queue depth is invalid, depth=%u.",
        queue->depth);

    *isFull = (((queue->head + 1U) % queue->depth) == queue->tail);
    return RT_ERROR_NONE;
}

rtError_t IsBarTaskQueueEmpty(BarTaskQueue* queue, bool* isEmpty)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(isEmpty == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue empty flag out ptr is null.");

    *isEmpty = (queue->head == queue->tail);
    return RT_ERROR_NONE;
}

rtError_t PushBarTask(BarTaskQueue* queue, const void* taskDesc, size_t taskDescSize, int32_t timeoutMs)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    BarTaskQueueMeta meta{};
    COND_RETURN_ERROR(
        TryGetQueueMeta(queue, meta) && meta.ubMirror, RT_ERROR_FEATURE_NOT_SUPPORT,
        "UB mirror queue uses single-task publish, not PushBarTask.");
    COND_RETURN_ERROR(taskDesc == nullptr, RT_ERROR_INVALID_VALUE, "Bar task desc is null.");
    COND_RETURN_ERROR(
        queue->depth < BAR_TASK_QUEUE_MIN_DEPTH, RT_ERROR_INVALID_VALUE, "Bar task queue depth is invalid, depth=%u.",
        queue->depth);
    COND_RETURN_ERROR(
        (taskDescSize == 0U) || (taskDescSize != queue->taskDescSize), RT_ERROR_INVALID_VALUE,
        "Bar task desc size mismatch, expect=%u, actual=%" PRIu64 ".", queue->taskDescSize,
        static_cast<uint64_t>(taskDescSize));
    COND_RETURN_ERROR(
        IsBarTaskQueueTerminated(queue), RT_ERROR_DEVICE_TASK_ABORT,
        "Bar task queue is terminated, task push is not allowed.");

    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    for (;;) {
        COND_RETURN_ERROR(
            IsBarTaskQueueTerminated(queue), RT_ERROR_DEVICE_TASK_ABORT,
            "Bar task queue is terminated while waiting for free slot, task push is not allowed.");
        bool isFull = false;
        (void)IsBarTaskQueueFull(queue, &isFull);
        if (!isFull) {
            break;
        }
        if ((timeoutMs >= 0) && ((std::chrono::steady_clock::now() - start) >= std::chrono::milliseconds(timeoutMs))) {
            RT_LOG(
                RT_LOG_ERROR, "Bar task queue wait free slot timeout, timeout=%dms, depth=%u, head=%u, tail=%u.",
                timeoutMs, queue->depth, queue->head, queue->tail);
            return RT_ERROR_CC_WORKER_TIMEOUT;
        }
        CCSpinWait(start);
    }

    const uint32_t head = queue->head;
    uint8_t* const desc = queue->taskDescList + static_cast<size_t>(head) * static_cast<size_t>(queue->taskDescSize);
    (void)memcpy_s(desc, static_cast<size_t>(queue->taskDescSize), taskDesc, taskDescSize);
    // 描述符写入必须先于 head 发布。
    __sync_synchronize();
    queue->head = (head + 1U) % queue->depth;
    __sync_synchronize();
    return RT_ERROR_NONE;
}

rtError_t GetCompletedBarTaskNum(BarTaskQueue* queue, uint32_t* completedNum)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(completedNum == nullptr, RT_ERROR_INVALID_VALUE, "Bar completed num out ptr is null.");

    const uint32_t completed = queue->complete;
    // complete 前进后才能读取设备写入的分片结果。
    __sync_synchronize();
    *completedNum = completed;
    return RT_ERROR_NONE;
}

rtError_t SetBarTaskQueueHostStatus(BarTaskQueue* queue, TaskQueueStatus status)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    UbQueueContext ctx{};
    const rtError_t ret = GetUbQueueContext(queue, ctx);
    if (ret == RT_ERROR_CONTINUE_EXECUTE) {
        __sync_synchronize();
        queue->hostStatus = status;
        __sync_synchronize();
        return RT_ERROR_NONE;
    }
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Get UB queue context failed, ret=%#x.", ret);
    return WriteUbHostStatus(queue, ctx, status);
}

rtError_t PublishUbSingleTask(BarTaskQueue* queue, const void* taskDesc, size_t taskDescSize)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(taskDesc == nullptr, RT_ERROR_INVALID_VALUE, "Bar task desc is null.");
    UbQueueContext ctx{};
    rtError_t ret = GetUbQueueContext(queue, ctx);
    if (ret == RT_ERROR_CONTINUE_EXECUTE) {
        RT_LOG(RT_LOG_ERROR, "PublishUbSingleTask: bar task queue is not a UB mirror queue.");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Get UB queue context failed, ret=%#x.", ret);
    COND_RETURN_ERROR(
        (taskDescSize == 0U) || (taskDescSize > queue->taskDescSize), RT_ERROR_INVALID_VALUE,
        "UB task desc size invalid, size=%zu, expect=%u.", taskDescSize, queue->taskDescSize);

    (void)ResetBarTaskQueue(queue);
    (void)memcpy_s(queue->taskDescList, static_cast<size_t>(queue->taskDescSize), taskDesc, taskDescSize);
    queue->head = 1U;
    ret = ctx.driver->MemCopySync(
        ctx.meta.devAddr, ctx.meta.totalSize, ctx.meta.hostAddr, ctx.meta.totalSize, RT_MEMCPY_HOST_TO_DEVICE);
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "UB queue body DMA failed, ret=%#x.", ret);

    ret = WriteUbHostStatus(queue, ctx, TaskQueueStatus::TASK_QUEUE_STATUS_WORKING);
    if (ret != RT_ERROR_NONE) {
        queue->hostStatus = TaskQueueStatus::TASK_QUEUE_STATUS_TERMINATED;
    }
    return ret;
}

rtError_t RefreshUbTaskQueueHeader(BarTaskQueue* queue, BarTaskQueue* header)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(header == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue header is null.");
    UbQueueContext ctx{};
    const rtError_t ret = GetUbQueueContext(queue, ctx);
    if (ret == RT_ERROR_CONTINUE_EXECUTE) {
        RT_LOG(RT_LOG_ERROR, "RefreshUbTaskQueueHeader: bar task queue is not a UB mirror queue.");
        return RT_ERROR_FEATURE_NOT_SUPPORT;
    }
    COND_RETURN_ERROR(ret != RT_ERROR_NONE, ret, "Get UB queue context failed, ret=%#x.", ret);

    return ctx.driver->MemCopySync(
        header, sizeof(BarTaskQueue), ctx.meta.devAddr, sizeof(BarTaskQueue), RT_MEMCPY_DEVICE_TO_HOST);
}

rtError_t GetBarTaskQueueDevAddr(BarTaskQueue* queue, uint64_t* devAddr)
{
    COND_RETURN_ERROR(queue == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue is null.");
    COND_RETURN_ERROR(devAddr == nullptr, RT_ERROR_INVALID_VALUE, "Bar task queue dev addr out ptr is null.");

    BarTaskQueueMeta meta{};
    COND_RETURN_ERROR(!TryGetQueueMeta(queue, meta), RT_ERROR_INVALID_VALUE, "Bar task queue is not created.");
    *devAddr = RtPtrToValue(meta.devAddr);
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
