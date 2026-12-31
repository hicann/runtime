/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "stream_jetty_context.h"
#include "error_message_manage.hpp"
#include <algorithm>
#include <string>
#include "drv/driver.hpp"
#include "error_code.h"
#include "securec.h"
#include "runtime.hpp"
#include "stream.hpp"
#include "stream_task_c.hpp"
#include "task_david.hpp"

namespace cce {
namespace runtime {
static std::string FormatJettyDepths(const std::vector<uint32_t>& depths)
{
    std::string result;
    for (const uint32_t depth : depths) {
        if (!result.empty()) {
            result += ',';
        }
        result += std::to_string(depth);
    }
    return result;
}

rtError_t StreamJettyContext::OrchestrateJetty(std::vector<uint32_t>& depths)
{
    return OrchestrateJetty(filledWqeCount, depths);
}

rtError_t StreamJettyContext::OrchestrateJetty(uint32_t wqeCount, std::vector<uint32_t>& depths)
{
    depths.clear();
    COND_RETURN_AND_MSG_OUTER(
        wqeCount > JETTY_DEPTH_MAX, RT_ERROR_JETTY_LIMIT, ErrorCode::EE1023, "Planning asynchronous copy queues",
        RtFmtMsg(
            "The asynchronous copy queue requires %u WQE slots, exceeding the limit of %u slots. "
            "Reduce the number of asynchronous copy tasks on the stream. For batch or 2D copies, "
            "reduce numBatches for aclrtMemcpyBatchAsync or height for aclrtMemcpy2dAsync",
            wqeCount, JETTY_DEPTH_MAX));

    RT_LOG(RT_LOG_INFO, "Orchestrate jetty, wqe_count=%u.", wqeCount);
    uint32_t remainingWqeCount = wqeCount;
    while (remainingWqeCount != 0U) {
        uint32_t depth = JETTY_QUEUE_MIN_DEPTH;
        while ((depth < remainingWqeCount) && (depth <= JETTY_QUEUE_MAX_DEPTH / 2U)) {
            depth *= 2U;
        }

        // Recompute the depth for the remainder; only the final queue contains NOP WQEs.
        if ((depth - remainingWqeCount) > JETTY_QUEUE_NOP_MAX_NUM) {
            depth /= 2U;
        }
        if (depths.size() >= JETTY_MAX_CASCADE_NUM) {
            depths.clear();
            return RT_ERROR_JETTY_LIMIT;
        }
        depths.push_back(depth);
        if (depth >= remainingWqeCount) {
            break;
        }
        remainingWqeCount -= depth;
    }
    RT_LOG(
        RT_LOG_INFO, "Finish jetty orchestration, wqe_count=%u, jetty_count=%zu, depths=[%s].", wqeCount, depths.size(),
        FormatJettyDepths(depths).c_str());
    COND_RETURN_ERROR(
        depths.size() == 0, RT_ERROR_INVALID_VALUE, "No need to orchestrate jetty, wqe_count=%u, max_count=%u.",
        wqeCount, JETTY_DEPTH_MAX);
    return RT_ERROR_NONE;
}

uint8_t* StreamJettyContext::GetWqeBufferByPos(uint32_t hostWqeBufferPos) const
{
    if (hostWqeBufferPos > filledWqeCount) {
        return nullptr;
    }

    const size_t index = hostWqeBufferPos / WQE_BUFFER_DEPTH;
    const uint32_t offset = (hostWqeBufferPos % WQE_BUFFER_DEPTH) * WQE_SIZE;

    if (index >= wqeBuffers.size() || wqeBuffers[index] == nullptr) {
        return nullptr;
    }

    return wqeBuffers[index].get() + offset;
}

uint8_t* StreamJettyContext::GetNextWqeBuffer() const
{
    if (filledWqeCount >= capacity) {
        return nullptr;
    }

    return GetWqeBufferByPos(filledWqeCount);
}

rtError_t StreamJettyContext::AllocWqeBuffer(Driver* driver)
{
    const uint64_t allocSize = static_cast<uint64_t>(WQE_BUFFER_DEPTH) * WQE_SIZE;
    void* hostPtr = nullptr;
    const rtError_t error = driver->HostMemAlloc(&hostPtr, allocSize, 0);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);

    if (hostPtr == nullptr) {
        return RT_ERROR_MEMORY_ALLOCATION;
    }

    auto buffer = std::unique_ptr<uint8_t[]>(RtPtrToPtr<uint8_t*>(hostPtr));
    const errno_t rc = memset_s(buffer.get(), allocSize, 0, allocSize);
    if (rc != EOK) {
        (void)driver->HostMemFree(buffer.release());
        return RT_ERROR_SEC_HANDLE;
    }

    wqeBuffers.push_back(std::move(buffer));
    return RT_ERROR_NONE;
}

bool StreamJettyContext::HasBoundJetty() const
{
    return std::any_of(
        jettyHandleList.cbegin(), jettyHandleList.cend(), [](const auto& jetty) { return jetty.second != 0ULL; });
}

rtError_t StreamJettyContext::ExpandCapacity(Driver* driver)
{
    if (driver == nullptr) {
        return RT_ERROR_DRV_NULL;
    }

    if (capacity + WQE_BUFFER_DEPTH > JETTY_DEPTH_MAX) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1023, "Expanding the capacity",
            RtFmtMsg(
                "The asynchronous copy queue cannot expand from %u to %u WQE slots because the limit is %u slots "
                "(used=%u). Reduce the number of asynchronous copy tasks on the stream. For batch or 2D copies, "
                "reduce numBatches for aclrtMemcpyBatchAsync or height for aclrtMemcpy2dAsync",
                capacity, capacity + WQE_BUFFER_DEPTH, JETTY_DEPTH_MAX, filledWqeCount));
        return RT_ERROR_JETTY_LIMIT;
    }

    const rtError_t error = AllocWqeBuffer(driver);
    COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    capacity += WQE_BUFFER_DEPTH;
    return RT_ERROR_NONE;
}

void StreamJettyContext::ReleaseBuffers(Driver* driver)
{
    if (driver == nullptr) {
        return;
    }

    for (size_t i = 0; i < wqeBuffers.size(); ++i) {
        if (wqeBuffers[i] != nullptr) {
            const rtError_t ret = driver->HostMemFree(wqeBuffers[i].release());
            if (ret != RT_ERROR_NONE) {
                RT_LOG(RT_LOG_ERROR, "HostMemFree failed, buf_idx=%zu, retCode=%#x.", i, ret);
            }
        }
    }
    wqeBuffers.clear();
    filledWqeCount = 0U;
    capacity = 0U;
}

// 计算一个任务的 WQE 中，有多少个落在当前这个 Jetty 上
uint32_t StreamJettyContext::CalcTaskWqeCountInJetty(const TaskWqeRecord& record, uint64_t sliceBegin, uint32_t depth)
{
    const uint64_t taskBegin = record.hostWqeBufferFirstPos;
    const uint64_t taskEnd = taskBegin + record.wqeCount;
    const uint64_t sliceEnd = sliceBegin + depth;

    // 取任务 WQE 区间与当前 Jetty 区间的交集 [begin, end)，begin 为较晚的起点，end 为较早的终点。
    // begin >= end 时两个区间无重叠，否则 end - begin 为该任务落在当前 Jetty 中的 WQE 数量。
    const uint64_t begin = std::max(taskBegin, sliceBegin);
    const uint64_t end = std::min(taskEnd, sliceEnd);

    return begin < end ? static_cast<uint32_t>(end - begin) : 0U;
}

} // namespace runtime
} // namespace cce
