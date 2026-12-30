/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "memset_common.h"
#include "api_impl_david.hpp"
#include "api_impl.hpp"
#include "memcpy_c.hpp"
#include "context.hpp"
#include "error_message_manage.hpp"
#include "npu_driver.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>
#include "dev_info_manage.h"

namespace cce {
namespace runtime {

// Perform 32-bit fill on Host memory (using SIMD acceleration).
// Boundary check is done by caller, destMax is for interface compatibility only.
rtError_t MemsetD32OnHost(void* dst, uint64_t destMax, uint32_t value, uint64_t count)
{
    (void)destMax; // Boundary check already done by caller
    uint32_t* dstPtr = static_cast<uint32_t*>(dst);
    RT_LOG(RT_LOG_DEBUG, "MemsetD32OnHost: dst=%p, count=%zu, value=0x%x", dst, count, value);
    MemsetD32Optimized(dstPtr, value, count);
    return RT_ERROR_NONE;
}

rtError_t CreateMemsetD32HostBuffer(
    const Device& device, const uint64_t count, const uint32_t fillVal, std::shared_ptr<void>& buffer)
{
    COND_RETURN_ERROR(
        count > (UINT64_MAX / sizeof(uint32_t)), RT_ERROR_INVALID_VALUE,
        "D32 memset count=%" PRIu64 " overflows byte size.", count);
    const uint64_t size = count * sizeof(uint32_t);
    Driver* const driver = device.Driver_();
    void* hostPtr = nullptr;
    const uint32_t deviceId = device.Id_();
    const rtError_t error = driver->HostMemAlloc(&hostPtr, size, deviceId, 0, 0);
    ERROR_RETURN(error, "Host alloc failed, size=%" PRIu64 "B, retCode=%#x.", size, static_cast<uint32_t>(error));
    NULL_PTR_RETURN_MSG(hostPtr, RT_ERROR_MEMORY_ALLOCATION);
    buffer.reset(hostPtr, [driver, deviceId](void* ptr) {
        const rtError_t freeError = driver->HostMemFree(ptr);
        if (freeError != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "Failed to free D32 memset host buffer, device_id=%u, retCode=%#x.", deviceId,
                static_cast<uint32_t>(freeError));
        }
    });
    MemsetD32Optimized(static_cast<uint32_t*>(hostPtr), fillVal, static_cast<size_t>(count));
    return RT_ERROR_NONE;
}

// Each H2D fragment retains the block until its DMA completes.
static rtError_t MemsetD32OnDeviceSingleBlock(
    void* curDst, uint64_t remainingMax, uint32_t value, uint64_t curCount, Stream* stm, bool isAsync, Device* device,
    MemcpyCaptureArgs* const copyArgs)
{
    std::shared_ptr<void> hostBuffer;
    rtError_t error = CreateMemsetD32HostBuffer(*device, curCount, value, hostBuffer);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    const uint64_t curBytes = curCount * sizeof(uint32_t);
    if (!isAsync) {
        return device->Driver_()->MemCopySync(
            curDst, remainingMax, hostBuffer.get(), curBytes, RT_MEMCPY_HOST_TO_DEVICE);
    }

    uint64_t offset = 0U;
    while (offset < curBytes) {
        const uint64_t requested = curBytes - offset;
        uint64_t realSize = 0U;
        error = MemcopyAsync(
            static_cast<char*>(curDst) + offset, remainingMax - offset, static_cast<char*>(hostBuffer.get()) + offset,
            requested, RT_MEMCPY_HOST_TO_DEVICE, stm, &realSize, hostBuffer, nullptr, nullptr, copyArgs);
        ERROR_RETURN(error, "Failed to copy D32 block, retCode=%#x.", static_cast<uint32_t>(error));
        COND_RETURN_ERROR(
            (realSize == 0U) || (realSize > requested), RT_ERROR_DRV_ERR,
            "Invalid D32 transfer size=%" PRIu64 ", valid range=(0, %" PRIu64 "] bytes, requested=%" PRIu64 ".",
            realSize, requested, requested);
        offset += realSize;
    }
    return RT_ERROR_NONE;
}

// D32 memset block-by-block ByMemcpy path: split by hardware single DMA limit,
// each block is SIMD-filled on host side then DMA-copied to device.
// Block size is from MemcpyAsync single max copy size.
rtError_t MemsetD32OnDeviceByMemcpy(
    void* dst, uint64_t destMax, uint32_t value, uint64_t count, Stream* stm, bool isAsync,
    MemsetCaptureArgs* const captureArgs)
{
    // Dynamically get block size (consistent with MemcpyAsync)
    const uint64_t blockBytes = CalculateMemcpyAsyncSingleMaxSize(RT_MEMCPY_HOST_TO_DEVICE);
    const uint64_t blockCount = blockBytes / sizeof(uint32_t);

    Context* curCtx = Runtime::Instance()->CurrentContext();
    Device* device = curCtx->Device_();

    RT_LOG(
        RT_LOG_DEBUG,
        "MemsetD32OnDevice: using block size=%" PRIu64 " bytes (%" PRIu64 " elements), total count=%" PRIu64,
        blockBytes, blockCount, count);

    MemcpyCaptureArgs copyArgs = {};
    copyArgs.memsetArgs = captureArgs;
    if (captureArgs != nullptr) {
        captureArgs->singleMaxSize = blockBytes;
    }
    uint64_t remainingCount = count;
    uint64_t doneBytes = 0;
    const uint64_t totalBytes = count * sizeof(uint32_t);

    while (remainingCount > 0) {
        const uint64_t curCount = (remainingCount >= blockCount) ? blockCount : remainingCount;
        const uint64_t curBytes = curCount * sizeof(uint32_t);

        void* curDst = static_cast<char*>(dst) + doneBytes;
        uint64_t remainingMax = destMax - doneBytes;

        const rtError_t err = MemsetD32OnDeviceSingleBlock(
            curDst, remainingMax, value, curCount, stm, isAsync, device, captureArgs != nullptr ? &copyArgs : nullptr);
        if (err != RT_ERROR_NONE) {
            return err;
        }
        remainingCount -= curCount;
        doneBytes += curBytes;
    }

    RT_LOG(RT_LOG_DEBUG, "MemsetD32OnDevice completed: total bytes=%" PRIu64, totalBytes);
    return RT_ERROR_NONE;
}

rtError_t MemsetD32OnDeviceByBatch(void* dst, uint64_t destMax, uint32_t value, uint64_t count, uint32_t memDevId)
{
    (void)memDevId;
    (void)destMax;
    const uint64_t totalBytes = count * sizeof(uint32_t);

    Context* curCtx = Runtime::Instance()->CurrentContext();
    Device* device = curCtx->Device_();

    void* fillBuf = nullptr;
    const rtError_t allocError = device->Driver_()->HostMemAlloc(&fillBuf, MEMSET_BATCH_BUF_SIZE, device->Id_(), 0, 0);
    if (allocError != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Failed to allocate host buffer for batch memset, size=%" PRIu64 "(bytes), retCode=%#x.",
            MEMSET_BATCH_BUF_SIZE, static_cast<uint32_t>(allocError));
        return allocError;
    }
    const ScopeGuard freeGuard([&device, &fillBuf]() { (void)device->Driver_()->HostMemFree(fillBuf); });

    const uint64_t fillCount = MEMSET_BATCH_BUF_SIZE / sizeof(uint32_t);
    MemsetD32Optimized(static_cast<uint32_t*>(fillBuf), value, fillCount);

    const uint64_t fillBufAddr = reinterpret_cast<uint64_t>(fillBuf);

    // Dispatch MemcpyBatch in 2MB chunks, each batch up to hal max descriptor count (4096).
    // Single batch covers up to 2MB x 4096 = 8GB, larger sizes split into multiple rounds.
    uint64_t done = 0U;
    while (done < totalBytes) {
        const uint64_t remain = totalBytes - done;
        // Ceiling division without overflow: use quotient + remainder instead of (remain + size - 1) / size
        const uint64_t batchCnt = remain / MEMSET_BATCH_BUF_SIZE + ((remain % MEMSET_BATCH_BUF_SIZE != 0U) ? 1U : 0U);
        const uint64_t realBatch = std::min(batchCnt, MEMSET_BATCH_MAX_COUNT);
        if (realBatch == 0U) {
            RT_LOG(
                RT_LOG_ERROR, "Invalid batch count, remain=%" PRIu64 ", fillBytes=%" PRIu64 ".", remain,
                MEMSET_BATCH_BUF_SIZE);
            return RT_ERROR_INVALID_VALUE;
        }

        // Build batch DMA descriptor table: src addresses point to the same template, dst addresses advance by offset
        std::vector<uint64_t> dsts(realBatch);
        std::vector<uint64_t> srcs(realBatch, fillBufAddr);
        std::vector<size_t> sizes(realBatch);

        for (uint64_t i = 0U; i < realBatch; ++i) {
            const uint64_t cur = std::min(MEMSET_BATCH_BUF_SIZE, totalBytes - done);
            dsts[i] = reinterpret_cast<uint64_t>(static_cast<char*>(dst) + done);
            sizes[i] = cur;
            done += cur;
        }

        RT_LOG(
            RT_LOG_DEBUG, "MemsetD32OnDeviceByBatch: batch=%" PRIu64 ", done=%" PRIu64 ", total=%" PRIu64 ".",
            realBatch, done, totalBytes);

        const rtError_t ret = NpuDriver::MemcpyBatch(dsts.data(), srcs.data(), sizes.data(), realBatch);
        if (ret != RT_ERROR_NONE) {
            if (ret == RT_ERROR_DRV_NOT_SUPPORT) {
                RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                    ErrorCode::EE1015,
                    "Setting the memory content to a specified 32-bit unsigned integer value synchronously",
                    "The current driver does not support batch memory copy through halMemcpyBatch.");
            }
            RT_LOG(RT_LOG_ERROR, "MemcpyBatch failed, retCode=%#x.", static_cast<uint32_t>(ret));
            return ret;
        }
    }
    return RT_ERROR_NONE;
}

// D32 memset Device unified entry, dispatches by sync/async and data size:
// - Async: try hardware SDMA Memset task first, fallback to ByMemcpy if not supported
// - Sync: >= 2MB goes ByBatch, < 2MB goes ByMemcpy
rtError_t MemsetD32OnDevice(
    void* dst, uint64_t destMax, uint32_t value, uint64_t count, Stream* stm, bool isAsync, uint32_t memDevId,
    const Device* const device, MemsetCaptureArgs* const captureArgs)
{
    const char* const funcDesc =
        isAsync ? "Setting the memory content to a specified 32-bit unsigned integer value asynchronously" :
                  "Setting the memory content to a specified 32-bit unsigned integer value synchronously";
    constexpr uint64_t maxCount = UINT64_MAX / sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        count > maxCount, RT_ERROR_INVALID_VALUE, funcDesc, count,
        RtFmtMsg("[0, %" PRIu64 "] elements, with count * 4 <= destMax", maxCount));
    const uint64_t totalBytes = count * sizeof(uint32_t);
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        totalBytes > destMax, RT_ERROR_INVALID_VALUE, funcDesc, totalBytes,
        RtFmtMsg("(0, %" PRIu64 "] bytes (count * 4 <= destMax)", destMax));

    NULL_PTR_RETURN_MSG(device, RT_ERROR_DEVICE_NULL);
    // Only async path tries SDMA Memset
    if (isAsync) {
        NULL_PTR_RETURN_MSG(stm, RT_ERROR_STREAM_NULL);
        const DevProperties& props = device->GetDevProperties();
        if (IsSupportMemsetTask(memDevId, device->Id_(), props)) {
            return DevMemSetAsyncByMemset(
                stm, dst, destMax, value, totalBytes, static_cast<uint32_t>(sizeof(uint32_t)), captureArgs);
        }
    }

    const auto devMemset32 = device->GetCachedDevInfoProcFunc().memProcFunc.devMemset32;
    if (devMemset32 != nullptr) {
        const rtError_t callbackError = devMemset32(dst, destMax, value, count, stm, isAsync);
        COND_RETURN_WITH_NOLOG(callbackError != RT_ERROR_CONTINUE_EXECUTE, callbackError);
    }

    // Sync path: >= 2MB goes ByBatch, < 2MB goes ByMemcpy
    if (!isAsync && (totalBytes >= MEMSET_D32_THRESHOLD)) {
        return MemsetD32OnDeviceByBatch(dst, destMax, value, count, memDevId);
    }

    return MemsetD32OnDeviceByMemcpy(dst, destMax, value, count, stm, isAsync, captureArgs);
}
} // namespace runtime
} // namespace cce
