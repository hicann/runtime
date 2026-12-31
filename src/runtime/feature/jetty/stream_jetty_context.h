/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef __CCE_RUNTIME_STREAM_JETTY_CONTEXT_H__
#define __CCE_RUNTIME_STREAM_JETTY_CONTEXT_H__

#include <cstdint>
#include <vector>
#include <memory>
#include <utility>
#include "jetty_pool.h"
#include "task_info.hpp"
#include "model.hpp"
namespace cce {
namespace runtime {

class Driver;

constexpr uint32_t JETTY_MAX_CASCADE_NUM = 9U;
constexpr uint32_t JETTY_QUEUE_MIN_DEPTH = 64U;
constexpr uint32_t JETTY_QUEUE_MAX_DEPTH = 32768U;
constexpr uint32_t JETTY_QUEUE_NOP_MAX_NUM = 100U; // 补齐所需的 NOP 不多于 100 个时直接使用当前档位

struct TaskJettySlice {
    uint64_t jettyHandle = 0ULL; // 当前分片对应的实际 handle
    uint32_t wqeCount = 0U; // 当前 Jetty 切片的有效WQE数，也是某个 Task 中的某一个 UB DB SQE的PI值
};

struct TaskWqeRecord {
    uint32_t wqeCount = 0U;              // 当前任务实际生成的有效 WQE 数量，不含 NOP
    uint32_t hostWqeBufferFirstPos = 0U; // 当前异步拷贝任务第一个WQE的在host wqe buffer中的位置
    std::vector<TaskJettySlice>
        jettySlices; // 当前任务最终被分到哪些 Jetty，以及每个 Jetty 承担多少个 WQE，在Capture End 阶段填充
};

struct StreamJettyContext {
    static constexpr uint32_t WQE_BUFFER_DEPTH = 2048U;
    static constexpr uint32_t WQE_SIZE = 64U; // sizeof(rtDavidSqe_t)
    static constexpr uint32_t JETTY_DEPTH_MAX = 32768U;

    // Host WQE buffers, each chunk is WQE_BUFFER_DEPTH * WQE_SIZE bytes
    std::vector<std::unique_ptr<uint8_t[]>> wqeBuffers;

    uint32_t filledWqeCount = 0U;
    uint32_t capacity = 0U;

    // Record of tasks that need jetty info patch: (taskInfo pointer, taskWqeRecord)
    std::vector<std::pair<TaskInfo*, TaskWqeRecord>> taskWqeRecords;
    JettyType jettyType = JettyType::JETTY_TYPE_MAX;
    // 按分段顺序，保存当前 context 每一段 Jetty 的深度及handle
    std::vector<std::pair<uint32_t, uint64_t>> jettyHandleList;
    ModelType modelType = ModelType::RT_MODEL_CAPTURE_MODEL;

    uint8_t* GetWqeBufferByPos(uint32_t hostWqeBufferPos) const;
    uint8_t* GetNextWqeBuffer() const;
    rtError_t ExpandCapacity(Driver* driver);
    void ReleaseBuffers(Driver* driver);

    rtError_t OrchestrateJetty(std::vector<uint32_t>& depths);
    static rtError_t OrchestrateJetty(uint32_t wqeCount, std::vector<uint32_t>& depths);
    bool HasBoundJetty() const;
    static uint32_t CalcTaskWqeCountInJetty(const TaskWqeRecord& record, uint64_t sliceBegin, uint32_t depth);

private:
    rtError_t AllocWqeBuffer(Driver* driver);
};

} // namespace runtime
} // namespace cce

#endif
