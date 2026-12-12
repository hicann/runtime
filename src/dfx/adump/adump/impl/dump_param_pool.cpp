/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 参数内存池实现。头文件注释为设计契约，此处为实现细节。
#include "dump_param_pool.h"
#include <cstdlib>
#include "log/hdc_log.h"

namespace Adx {

DumpParamPool& DumpParamPool::Instance()
{
    static DumpParamPool instance;
    return instance;
}

bool DumpParamPool::AppendBlock()
{
    // 池块必须是 host 内存（host 逐字段填 DumpOpParamWithId 后交 runtime H2D 拷贝）；
    // device 内存 host 直接写即 SIGSEGV。
    void* block = std::calloc(SEGS_PER_BLOCK, SEGMENT_SIZE);
    if (block == nullptr) {
        IDE_LOGE(
            "Dump param pool append block failed, size: %zu bytes, keep free count(%zu), caller degrades to old path.",
            SEGS_PER_BLOCK * SEGMENT_SIZE, freeSegs_.size());
        return false;
    }
    blocks_.emplace_back(block);
    const uint32_t blockIdx = static_cast<uint32_t>(blocks_.size() - 1U);
    for (uint32_t i = 0U; i < SEGS_PER_BLOCK; ++i) {
        (void)freeSegs_.emplace(blockIdx * static_cast<uint32_t>(SEGS_PER_BLOCK) + i);
    }
    IDE_LOGI("Dump param pool appended block#%u, addr: %p, total segs: %zu.", blockIdx, block, freeSegs_.size());
    return true;
}

DumpParamPool::SegRef DumpParamPool::Acquire(void** segAddr)
{
    if (segAddr == nullptr) {
        return SegRef{};
    }
    *segAddr = nullptr;
    const std::lock_guard<std::mutex> lock(mtx_);
    if (!inited_) {
        inited_ = true; // 懒开池：未开 dump 的进程零占用
        if (!AppendBlock()) {
            inited_ = false;
            return SegRef{};
        }
    }
    if (freeSegs_.empty() && !AppendBlock()) {
        return SegRef{};
    }
    const uint32_t segIdx = *freeSegs_.begin();
    (void)freeSegs_.erase(freeSegs_.begin());
    const uint32_t blockIdx = segIdx / static_cast<uint32_t>(SEGS_PER_BLOCK);
    const size_t offset = static_cast<size_t>(segIdx % static_cast<uint32_t>(SEGS_PER_BLOCK)) * SEGMENT_SIZE;
    uint8_t* base = static_cast<uint8_t*>(blocks_[blockIdx]);
    *segAddr = static_cast<void*>(base + offset);
    SegRef ref{};
    ref.isPoolIndex = true;
    ref.poolIndex = segIdx;
    return ref;
}

void DumpParamPool::Release(const SegRef& segRef)
{
    if (!segRef.isPoolIndex) {
        return; // 裸地址格子（降级路径）：调用方自管
    }
    const std::lock_guard<std::mutex> lock(mtx_);
    const uint32_t total = static_cast<uint32_t>(blocks_.size()) * static_cast<uint32_t>(SEGS_PER_BLOCK);
    if (segRef.poolIndex >= total) {
        IDE_LOGW("Dump param pool release invalid index %u (total %u), ignore.", segRef.poolIndex, total);
        return;
    }
    (void)freeSegs_.emplace(segRef.poolIndex); // set 幂等：重复归还自动去重
}

void DumpParamPool::Reset()
{
    const std::lock_guard<std::mutex> lock(mtx_);
    for (void* blk : blocks_) {
        std::free(blk);
    }
    blocks_.clear();
    freeSegs_.clear();
    inited_ = false;
    IDE_LOGI("Dump param pool reset.");
}

DumpParamPool::~DumpParamPool() { Reset(); }

} // namespace Adx
