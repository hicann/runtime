/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef DUMP_MEMORY_H
#define DUMP_MEMORY_H

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>
#include "context_guard.h"

namespace Adx {
// pcie through 内存地址区间（device 侧地址空间中映射自 host 内存的那一段）。
// rtHostGetDevicePointerAddrRange 两段式查询：先 count 后 range，按 devId 缓存。
struct PcieThroughAddrRange {
    uintptr_t startAddr = 0U;
    uintptr_t endAddr = 0U;
};

// IsPcieThroughAddr 的"任意设备"哨兵值（并集判定）
constexpr uint32_t PCIE_THROUGH_ANY_DEVICE = 0xFFFFFFFFU;

// 设备地址预校验结果（rtMemGetInfoByType ADDR_CHECK）
enum class DeviceAddrCheckResult : int32_t {
    kValid = 0,        // 校验通过
    kInvalid = 1,      // 地址非法或校验接口返回其他错误
    kNotSupported = 2, // 芯片/驱动不支持该接口（207000），调用方应跳过校验直接尝试拷贝
};

class DumpMemory {
public:
    // 设备地址预校验统一封装：rtMemGetInfoByType(RT_MEM_INFO_TYPE_ADDR_CHECK)。
    // 返回 kNotSupported 表示芯片/驱动不支持该接口（ACL_ERROR_RT_FEATURE_NOT_SUPPORT=207000），
    // 调用方按"跳过地址预校验、直接尝试 rtMemcpy/D2H"处理，而不是判定地址非法。
    // 地址非法（kInvalid）时在本函数内打印错误日志
    static DeviceAddrCheckResult CheckDeviceAddr(int32_t deviceId, const void* addr);
    static int32_t CheckDeviceMemory(int32_t deviceId, const void* addr);
    // 普通 host → host 拷贝：rtMallocHost + RT_MEMCPY_HOST_TO_HOST（master 既有语义）。
    // 适用栈上/堆上普通 host 结构体搬家（如异常现场 rtExceptionInfo 拷给恢复线程）；
    // 与 pcie-through 无关——register 地址按 D2H 走 CopyPcieThroughToHost，勿混用。
    static void* CopyHostToHost(const void* hostMem, uint64_t memSize);
    // pcie-through 地址 → host 的拷贝：源是驱动侧 device 语义的 register 地址，方向固定 D2H
    // （H2H 一律 107000）。仅限 IsPcieThroughAddr 命中路径调用，禁止用于普通 host 内存拷贝。
    static void* CopyPcieThroughToHost(const void* hostMem, uint64_t memSize);
    static void* CopyHostToDevice(const void* hostMem, uint64_t memSize);
    static void* CopyDeviceToHost(const void* devMem, uint64_t memSize, int32_t devId = -1);
    // 本线程直拷变体：调用线程必须持有 context（异常 dump 线程等）——直接
    // rtMallocHost+rtMemcpy，不投递 CopyWorker、不依赖 worker 就绪；
    // CopyDeviceToHost 的 worker 投递语义面向无 context 的 HDC 回调线程，两者分工。
    static void* CopyDeviceToHostDirect(const void* devMem, uint64_t memSize);
    static void* CopyDeviceToHostEx(const void* devMem, uint64_t memSize);
    // 判向-分派单一入口："IsPcieThroughAddr 判定 → 命中 pcie-through 拷贝 / 未命中
    // D2H"的统一收敛。按线程形态二选一：
    //   - byWorker=true：调用线程是 HDC 回调线程（无 context）——投递 CopyWorker 执行
    //     （pcie-through/HBM 统一走 CopyDeviceToHost 投递，判向在 worker 侧）。
    //   - byWorker=false：调用线程持 context（异常 dump 线程）——直拷
    //     （pcie-through 走 CopyPcieThroughToHost；普通 HBM 走 CopyDeviceToHostDirect，
    //     不依赖 worker 就绪——投递语义下 worker 未就绪会丢异常 dump 参数）。
    // 失败返回 nullptr，由调用方按字节守恒写零占位。dump_core 两处内联拷贝因失败语义不同
    // （跳过条目而非零占位）未纳入，保留原样。
    static void* CopyTensorData(const void* src, uint64_t size, uint32_t devId, bool byWorker);
    // 落盘/回调线程绑定设备上下文：rtMallocHost/rtMemcpy 依赖当前线程的 context，
    // 未绑定时返回 107002(0x1A1FA)。
    // 注意：不能在 HDC 回调线程里调 rtSetDevice（驱动侧重入挂死，此后 host 不再
    // 处理任何 dump 消息）；必须由持有 context 的线程先 SaveCurrentContext()，
    // 回调线程再 BindCurrentThreadDevice()。
    static void SaveCurrentContext();
    static void BindCurrentThreadDevice();
    // 确保当前线程有可用 context（整网 GE 执行后 worker 绑定的 ctx 会失效）。
    // 返回 true 表示可用；内部按「查→重设 savedCtx→rtSetDevice」三级恢复。
    static bool EnsureDeviceBound(int32_t hintDevId = -1);
    // 数据回传请求携带的 deviceId，供 worker 在无 ctx 时 rtSetDevice 自恢复。
    static void SetDeviceIdHint(int32_t devId);
    static void FreeHost(void*& hostMem);
    static void FreeDevice(void*& devMem);

    // 拷贝方向判定：共用一把尺子（正常 dump 数据回传 判向 / 异常 dump 根因检测与 拷贝）。
    // 获取 devId 的 pcie through 地址区间（含缓存；range 传出区间列表的只读视图）。
    // 查询失败/平台不支持返回 false，调用方跳过检测走原逻辑（降级出口）。
    static bool GetPcieThroughAddrRanges(uint32_t devId, const std::vector<PcieThroughAddrRange>*& ranges);
    // 判定 [addr, addr+size) 是否与任一 pcie through 区间相交；未查询/查询失败一律返回 false。
    // 判向：地址是否落在 pcie through（host register 映射到 device 地址空间）区间内。
    // 按设备分表判定（多卡不并集）；PCIE_THROUGH_ANY_DEVICE 哨兵按全部区间并集
    // （兼容面）。未缓存到该 devId 时退化为并集兜底（保守判向：H2H 失败退化零占位，不漏判）。
    static bool IsPcieThroughAddr(const void* addr, uint64_t size, uint32_t devId);

private:
    static bool InitPcieThroughAddrRanges(uint32_t devId);
    // 驱动查询与区间构建（无锁无缓存，可在 pcieThroughMtx_ 临界区外执行）：
    // 双检懒初始化的查询半段——IsPcieThroughAddr 缓存 miss 时锁外调用。
    static bool QueryPcieThroughRanges(uint32_t devId, std::vector<PcieThroughAddrRange>& outRanges);
    static std::mutex pcieThroughMtx_;
    // savedCtx_/savedCtxs_ 的并发防护：user 下发线程（SaveCurrentContext 写）与
    // CopyWorker 线程（Bind/Ensure 读）并发到达——std::map 插入触发 rebalance 时并发
    // find 属未定义行为。与 pcieThroughRanges_ 同一纪律：一切读写持锁，临界区内只做
    // 查找/插入，不含 rt 调用。
    static std::mutex savedCtxMtx_;
    // 按设备分槽保存的 rtContext：下发线程（有 context）在 SaveCurrentContext 时
    // 以自身 deviceId 存入；worker 恢复 context 时按请求 deviceId 取本设备槽位，
    // 避免多设备下绑定到其他设备的 context（跨设备 rtMemcpy 失败 → 零占位丢数据）。
    static std::map<uint32_t, void*> savedCtxs_;
    // 兼容兜底：最后观测到的 context（分槽 miss 时使用，单设备等价于分槽）。
    static void* savedCtx_;
    // 设备号提示：仅图捕获路径（DumpManager）写入，供 worker 启动绑定与无 devId 的兼容路径兜底。
    static std::atomic<int32_t> g_deviceIdHint;
    // devId -> 区间列表；onceFailed 标记该 devId 已确认不支持，避免重复探测。
    static std::map<uint32_t, std::vector<PcieThroughAddrRange>> pcieThroughRanges_;
};

#define HOST_RT_MEMORY_GUARD(var)        \
    MAKE_CONTEXT_GUARD(var, [&var]() {   \
        if ((var) != nullptr) {          \
            DumpMemory::FreeHost((var)); \
        }                                \
    })

#define DEVICE_RT_MEMORY_GUARD(var)        \
    MAKE_CONTEXT_GUARD(var, [&var]() {     \
        if ((var) != nullptr) {            \
            DumpMemory::FreeDevice((var)); \
        }                                  \
    })
} // namespace Adx
#endif // DUMP_MEMORY_H