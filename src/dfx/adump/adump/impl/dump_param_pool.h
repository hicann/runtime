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
#include <set>
#include <vector>

namespace Adx {

// 参数内存池：新算子 36B 定长参数的 host 内存格子池。
// 新算子参数是 DumpOpParamWithId 36B 定长（tensor 描述不随 proto 下发），定长才有池化价值：
//   预分配大块 host 内存、按 36B 切格子、空闲集管理。
// 生命周期：
//   Acquire —— 下发路径取格子（填参后随 launch 下发）
//   Release —— 回收路径还格子（dump 完成/流销毁回调触发）
//   ResetForUt —— 仅 UT 复位用（生产不调）
// 块内存进程级常驻：Acquire 之后到 launch 内部 H2D 拷贝完成之前是在用窗口，
//   而 AdumpUnSetDump 可被任意用户线程并发调用——窗口内整池释放是 host 侧 UAF。
//   故 UnSetDumpConfig 不释放池，格子归还即可复用；块在析构统一释放（纯 free 无
//   线程配合需求）。常驻量有界：登记容量护栏 65536 条 → 最多 256 块 ≈ 2.3MB。
// 降级：池耗尽追加新块；追加失败返回无效 SegRef，调用方降级走老算子路径。
// SegRef：isPoolIndex=true 时 poolIndex 是格子编号（Release 按此归还）；
//   =false 时参数不在池内（降级路径裸地址），Release 无操作。
class DumpParamPool {
public:
    // 格子引用：无效表示降级/失败
    struct SegRef {
        bool isPoolIndex{false};
        uint32_t poolIndex{0U};
    };

    static DumpParamPool& Instance();

    // 取一个 36B 格子：返回 SegRef + 段地址（*segAddr）。失败返回 SegRef{} 且 *segAddr=nullptr。
    // 线程安全（下发 可多线程下发）。
    SegRef Acquire(void** segAddr);

    // 归还格子：仅处理池内格子（isPoolIndex=true 且 poolIndex 合法）；
    // 裸地址格子（降级路径）调用方自管——本函数对其无操作，幂等重复归还安全。
    void Release(const SegRef& segRef);

    // 仅 UT 复位用：清空管理结构并释放块（生产路径不调用——生命周期契约见文件头）。
    // 之后可重新 Acquire（重新开池）。
    void ResetForUt();

    // 供 UT/统计：当前空闲格子数 / 总格子数 / 块数。
    size_t FreeCount() const;
    size_t TotalCount() const;
    size_t BlockCount() const;

    // 格子大小（36B，DumpOpParamWithId 的 sizeof 由使用方保证一致——定长契约）
    static constexpr size_t SEGMENT_SIZE = 36U;
    // 每块格子数：256 格 = 9KB/块，追加粒度（首次与耗尽时同值）
    static constexpr size_t SEGS_PER_BLOCK = 256U;

private:
    DumpParamPool() = default;
    // 析构释放全部块（与 AppendBlock 的 std::calloc 配对）。纯 free 无线程配合需求。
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
    // 互斥：Acquire/Release/ResetForUt 并发（多线程下发 + 回收回调线程）；
    // 锁在实现文件内（PoolMtx()），头文件不拉 <mutex> 保持轻依赖
};

} // namespace Adx
#endif // ADUMP_IMPL_DUMP_PARAM_POOL_H
