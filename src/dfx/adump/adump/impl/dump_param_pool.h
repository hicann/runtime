/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_IMPL_DUMP_PARAM_POOL_H
#define ADUMP_IMPL_DUMP_PARAM_POOL_H

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <set>
#include <vector>

namespace Adx {

// 参数内存池：新算子 DumpOpParamWithId 36B 定长参数的 host 内存格子池
//   （预分配大块、按 36B 切格、空闲集管理）。
// 生命周期：
//   Acquire —— 下发路径取格子（填参后随 launch 下发）
//   Release —— 回收路径还格子（dump 完成/流销毁回调触发）
//   Reset —— 释放全部块并关池（析构复用；UT 用例间复位）
// 块内存进程级常驻：Acquire 之后到 launch 内部 H2D 拷贝完成之前是在用窗口，
//   而 AdumpUnSetDump 可被任意用户线程并发调用——窗口内整池释放是 host 侧 UAF。
//   故 UnSetDumpConfig 不释放池，格子归还即可复用；块在析构统一释放。常驻量有界：
//   登记容量护栏 65536 条 → 最多 256 块 ≈ 2.3MB。
// 降级：池耗尽追加新块；追加失败返回无效 SegRef，调用方降级走老算子路径。
class DumpParamPool {
public:
    // 格子引用：isPoolIndex=true 时 poolIndex 是格子编号；
    // =false 时参数不在池内（降级路径裸地址），Release 无操作。
    struct SegRef {
        bool isPoolIndex{false};
        uint32_t poolIndex{0U};
    };

    static DumpParamPool& Instance();

    // 取一个 36B 格子：返回 SegRef + 段地址（*segAddr）。失败返回 SegRef{} 且 *segAddr=nullptr。
    SegRef Acquire(void** segAddr);

    // 归还格子（幂等）；裸地址格子无操作，调用方自管。
    void Release(const SegRef& segRef);

    // 释放全部块并关池，之后可重新 Acquire。UT 用例间复位复用；生产路径勿调——
    // 在用窗口内（Acquire 后、H2D 完成前）重置是 host 侧 UAF，见文件头生命周期契约。
    void Reset();

    // 格子大小（与 DumpOpParamWithId 的 36B 定长契约一致）
    static constexpr size_t SEGMENT_SIZE = 36U;
    // 每块格子数：256 格 = 9KB/块，追加粒度（首次与耗尽时同值）
    static constexpr size_t SEGS_PER_BLOCK = 256U;

private:
    DumpParamPool() = default;
    // 析构统一释放全部块。
    ~DumpParamPool();
    DumpParamPool(const DumpParamPool&) = delete;
    DumpParamPool& operator=(const DumpParamPool&) = delete;

    // 追加一块 host 内存并切格子入空闲表；失败返回 false（上层走降级）
    bool AppendBlock();

    // 块基址列表（每块 SEGMENT_SIZE*SEGS_PER_BLOCK 字节 host 内存）
    std::vector<void*> blocks_;
    // 空闲格子编号集（升序，Acquire 取首；编号 = blockIdx*SEGS_PER_BLOCK + offsetInBlock）
    std::set<uint32_t> freeSegs_;
    // 首次懒初始化标记（Acquire 时才开池——未开 dump 时零占用）
    bool inited_{false};
    // 互斥：Acquire/Release/Reset 并发（多线程下发 + 回收回调线程）。
    std::mutex mtx_;
};

} // namespace Adx
#endif // ADUMP_IMPL_DUMP_PARAM_POOL_H
