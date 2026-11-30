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
#include <mutex>
#include "log/hdc_log.h"

namespace Adx {
namespace {
// 懒初始化的池级互斥（std::mutex 非平凡初始化，用指针 + 函数内静态首次构造）
std::mutex& PoolMtx()
{
    static std::mutex mtx;
    return mtx;
}
} // namespace

DumpParamPool& DumpParamPool::Instance()
{
    static DumpParamPool instance;
    return instance;
}

bool DumpParamPool::AppendBlock()
{
    // 池块必须是 **host 内存**：领到格子后由 host 侧逐字段填 DumpOpParamWithId（36B），
    // 再以 argsInfo.isNoNeedH2DCopy=0 交给 runtime 做 H2D 拷贝。
    // 若用 device 内存，host 直接写该地址即 SIGSEGV。
    void* block = std::calloc(SEGS_PER_BLOCK, SEGMENT_SIZE);
    if (block == nullptr) {
        IDE_LOGW(
            "Dump param pool append block failed, keep free count(%zu), caller degrades to old path.",
            freeSegs_.size());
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
    const std::lock_guard<std::mutex> lock(PoolMtx());
    if (!inited_) {
        inited_ = true; // 懒开池：首个 Acquire 才占 host 内存——未开 dump 的进程零占用
        if (!AppendBlock()) {
            inited_ = false;
            return SegRef{}; // 追加失败→无效 SegRef，下发 降级走老算子路径
        }
    }
    if (freeSegs_.empty() && !AppendBlock()) {
        return SegRef{}; // 池耗尽且追加失败→降级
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
        return; // 裸地址格子（降级路径）：调用方自管，幂等无操作
    }
    const std::lock_guard<std::mutex> lock(PoolMtx());
    const uint32_t total = static_cast<uint32_t>(blocks_.size()) * static_cast<uint32_t>(SEGS_PER_BLOCK);
    if (segRef.poolIndex >= total) {
        IDE_LOGW("Dump param pool release invalid index %u (total %u), ignore.", segRef.poolIndex, total);
        return;
    }
    if (freeSegs_.find(segRef.poolIndex) != freeSegs_.end()) {
        return; // 重复归还：幂等，不重复入表（set 天然去重，此处显式短路省一次插入）
    }
    (void)freeSegs_.emplace(segRef.poolIndex);
}

DumpParamPool::~DumpParamPool()
{
    // 池块进程级常驻的最终释放点（静态析构期，free 与 AppendBlock 的 std::calloc 配对）。
    // 不加池锁：函数级静态锁与本单例的析构先后无保证，exit 期取锁反而引入风险；
    // 静态析构晚于业务/回调线程退出，纯 free 无竞争窗口。
    for (void* blk : blocks_) {
        std::free(blk);
    }
    blocks_.clear();
    freeSegs_.clear();
}

void DumpParamPool::ResetForUt()
{
    // 仅 UT 复位用（生产不调用）：与析构同款释放 + 关池标记，供用例从干净池起步。
    const std::lock_guard<std::mutex> lock(PoolMtx());
    for (void* blk : blocks_) {
        std::free(blk);
    }
    blocks_.clear();
    freeSegs_.clear();
    inited_ = false; // 复位后可重新 Acquire（重新开池）
    IDE_LOGI("Dump param pool reset for ut.");
}

size_t DumpParamPool::FreeCount() const
{
    const std::lock_guard<std::mutex> lock(PoolMtx());
    return freeSegs_.size();
}

size_t DumpParamPool::TotalCount() const
{
    const std::lock_guard<std::mutex> lock(PoolMtx());
    return blocks_.size() * SEGS_PER_BLOCK;
}

size_t DumpParamPool::BlockCount() const
{
    const std::lock_guard<std::mutex> lock(PoolMtx());
    return blocks_.size();
}

} // namespace Adx
