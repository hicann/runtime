/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "dump_memory.h"
#include <condition_variable>
#include <chrono>
#include <deque>
#include <future>
#include <mutex>
#include <set>
#include <utility>
#include <pthread.h>
#include <thread>
#include "runtime/mem.h"
#include "runtime/rt.h"
// rtHostGetDevicePointerAddrRange/rtAddrRange 声明在 runtime 内部头（非 pkg_inc 公开面），
// include 路径已含 src/inc（acl 侧 "runtime/rt_inner_*.h" 同款先例）。
#include "rt_inner_mem.h"
// 上头同名函数补一份带 weak 属性的重复声明（GCC 重复声明合并，属性衰变为
// weak undefined）：该 API 较新（滞后 runtime 的固件分支可能无此符号），weak 化后符号缺失时
// 解析为 nullptr 而非链接期失败，运行时判空落到降级——与 halGetVdevNum 等既有弱符号先例
// 同款（adump_dsmi.cpp）。
extern "C" __attribute__((weak)) rtError_t rtHostGetDevicePointerAddrRange(rtAddrRange* addrRange, uint32_t* count);
#include "log/hdc_log.h"
#include "adump_pub.h"

namespace Adx {
namespace {
constexpr uint16_t ADUMP_MODULE_NAME_U16 = static_cast<uint16_t>(IDEDD);

// 驱动确定性"不支持 pcie through 地址区间查询"的进程级标记（见 InitPcieThroughAddrRanges）。
// 与调用时机无关，置位后永久关闭检测，避免无 context 的回调线程反复 ioctl。
std::atomic<bool> g_pcieThroughUnsupported{false};
// rt 层把驱动的 RT_ERROR_DRV_NOT_SUPPORT 转成 ACL_ERROR_RT_FEATURE_NOT_SUPPORT 返回
// （见 src/runtime/api/api_c_host_memory.cc 的 COND_RETURN_WITH_NOLOG）。此处用字面量
// 而非 acl 错误码头，避免 adump 为了一个错误码额外引入 acl 头依赖。
constexpr rtError_t RT_PCIE_THROUGH_UNSUPPORTED = 207000;

// D2H 拷贝必须在**自有线程**里执行：HDC 接收回调线程里调用任何 runtime 接口
// （rtMallocHost / rtSetDevice / rtCtxSetCurrent）都会在驱动侧重入死锁，
// 此后 host 不再处理任何 dump 消息。
// 因此这里维护一个常驻拷贝 worker：回调线程只投递任务并等待结果。
struct DevToHostTask {
    const void* devMem = nullptr;
    uint64_t memSize = 0U;
    // 设备号快照：投递时从全局 hint 拷出。多线程并发投递不同 devId 时全局
    // hint 会被后到者覆盖，worker 必须按任务快照恢复该任务所属设备的 context。
    int32_t devId = -1;
    // 结果经 std::promise 回传（get 自带异常传播）。
    std::promise<void*> result;
};

// 注意：下面的同步对象**故意不析构**（new 出来不 delete）：常驻 worker 一直阻塞在
// cv 上，若用静态对象，进程退出时静态析构会与阻塞线程竞争同一 mutex/cv，exit 阶段
// 挂死。worker 进程级常驻（不随 dump 关闭停止）：只依赖本 ctx（永不销毁）与任务的
// 栈生命周期（提交方同步等待完成），不引用任何随 UnSetDumpConfig 释放的资源——
// 不存在"其他资源先释放、线程仍在使用"的悬垂；进程退出时随进程整体终止。
struct CopyWorkerCtx {
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<DevToHostTask*> queue;
    bool started = false;
    bool ready = false;
    // 上一次"有界等待就绪"已超时：说明线程确实起不来（创建失败/初始化卡死）。
    // 置位后后续拷贝直接降级，不再每次白等 1 秒；worker 后来真就绪时由 loop 清掉（自愈）。
    bool waitTimedOut = false;
};

// fork 处理（与 adx_dump_record / kernel_dfx_dumper 的 atfork 先例同款）。
// 拿住 ctx 锁再 fork，保证子进程看到的是临界区外的稳定状态；子进程里 worker 线程
// 并不存在，若沿用父进程的 started/ready 标志，后续任务入队后无人消费，发起方在
// future.get() 上永久阻塞，且 StartCopyWorker 因 started=true 不再拉起线程。
// 回调里只走这个裸指针、不再经 Ctx()：atfork 是在 Ctx() 的静态初始化里注册的，
// 回调反过来调 Ctx() 会撞上同一份静态初始化。
CopyWorkerCtx* g_copyWorkerCtx = nullptr;

void PrepareCopyWorkerFork()
{
    if (g_copyWorkerCtx != nullptr) {
        g_copyWorkerCtx->mtx.lock();
    }
}

void ParentCopyWorkerFork()
{
    if (g_copyWorkerCtx != nullptr) {
        g_copyWorkerCtx->mtx.unlock();
    }
}

void ChildCopyWorkerFork()
{
    if (g_copyWorkerCtx == nullptr) {
        return;
    }
    // 队列里残留的是父进程其它线程投递的任务——这些线程在子进程里不存在，拷贝它们
    // 既无意义（结果无人取）又会读到父进程地址空间的内容，直接丢弃。
    g_copyWorkerCtx->queue.clear();
    g_copyWorkerCtx->started = false;
    g_copyWorkerCtx->ready = false;
    g_copyWorkerCtx->waitTimedOut = false;
    g_copyWorkerCtx->mtx.unlock();
}

CopyWorkerCtx& Ctx()
{
    // 首次创建 ctx 时注册 atfork：早于任何一次 StartCopyWorker，因此任何可能在
    // worker 起来之后发生的 fork 都已被覆盖。atfork 失败只降级（日志），不影响拷贝。
    static CopyWorkerCtx* ctx = [] {
        g_copyWorkerCtx = new CopyWorkerCtx();
        const int32_t ret = pthread_atfork(PrepareCopyWorkerFork, ParentCopyWorkerFork, ChildCopyWorkerFork);
        if (ret != 0) {
            IDE_LOGW("call pthread_atfork for dump copy worker failed, ret: %d", ret);
        }
        return g_copyWorkerCtx;
    }();
    return *ctx;
}

thread_local bool g_inCopyWorker = false;

// D2H 拷贝唯一原语（所有调用方共用，避免多份同构实现漂移）——
// 分配 host 缓冲 + rtMemcpy(D2H) + 失败释放返回 nullptr。
void* DoRtCopyToHost(const void* mem, uint64_t memSize);

void CopyWorkerLoop()
{
    g_inCopyWorker = true;
    // 不在启动时抢绑 context：启动那一刻没有任何请求的设备号，只能拿"最后观测"的兜底槽，
    // 多卡并发下反而会绑到别的卡。绑定一律按任务自带的 devId 快照在任务前置检查里完成
    // （见 loop 内的 EnsureDeviceBound(task->devId)）。
    {
        const std::lock_guard<std::mutex> lock(Ctx().mtx);
        Ctx().ready = true;
        Ctx().waitTimedOut = false; // 迟到的就绪：清掉超时标记，后续拷贝恢复等待语义
    }
    Ctx().cv.notify_all();
    for (;;) {
        DevToHostTask* task = nullptr;
        {
            std::unique_lock<std::mutex> lock(Ctx().mtx);
            Ctx().cv.wait(lock, [] { return !Ctx().queue.empty(); });
            task = Ctx().queue.front();
            Ctx().queue.pop_front();
        }
        // 逐任务前置确保 context：整网（aclmdlExecute/GE）执行后 worker 启动时绑定的 context
        // 会失效，直接拷贝将 rtMallocHost 报 107002（context is null）并在 runtime 层打印
        // ERROR 五连。前置检查消除该 ERROR 噪声（rtCtxGetCurrent 是线程本地读，开销可忽略），
        // 恢复仍走三级（查当前 → 重设保存的 ctx → 按请求 deviceId rtSetDevice 兜底）。
        (void)DumpMemory::EnsureDeviceBound(task->devId);
        void* hostMem = DoRtCopyToHost(task->devMem, task->memSize); // 唯一原语（两类源同按 D2H）
        if (hostMem == nullptr) {
            // 前置恢复失败（保存的 context 均失效）时的最后重试：恢复路径内部已打 ERROR。
            if (DumpMemory::EnsureDeviceBound(task->devId)) {
                hostMem = DoRtCopyToHost(task->devMem, task->memSize);
                if (hostMem != nullptr) {
                    IDE_LOGI(
                        "D2H copy retry after rebinding context succeeded, size=%llu.",
                        static_cast<unsigned long long>(task->memSize));
                }
            }
        }
        task->result.set_value(hostMem);
    }
}

// 只启动 worker，**不等待**就绪：调用点可能在 HDC 回调线程上，任何等待都可能把回调拖死。
void StartCopyWorker()
{
    const std::lock_guard<std::mutex> lock(Ctx().mtx);
    if (Ctx().started) {
        return;
    }
    try {
        std::thread worker(CopyWorkerLoop);
        worker.detach();
        Ctx().started = true;
    } catch (...) {
        IDE_LOGE("Start dump D2H copy worker failed, fall back to inline copy.");
    }
}

// worker 就绪等待上限：只需覆盖线程创建 + 一次 context 绑定的耗时，取 1 秒留足余量；
// 超时仍降级，不把回调线程堵在这里。
constexpr int64_t COPY_WORKER_READY_TIMEOUT_MS = 1000;

// 等拷贝 worker 就绪（有界等待，不是立刻读标志）：
//   - 正常时序下 worker 由 SaveCurrentContext 先行拉起并早已置位，本函数立即返回 true；
//   - 刚拉起线程的那一刻（含 fork 出来的子进程：atfork 把 started/ready 复位后，
//     SaveCurrentContext 会重新拉起线程）worker 还没跑完初始化，只读标志会读到 false，
//     于是第一个拷贝白白降级成零占位。等一小段即可，这也是子进程首个拷贝能成功的前提；
//   - 超时说明 worker 确实起不来（线程创建失败），仍按未就绪降级——调用线程是 HDC 回调
//     线程，绝不能在这里直拷（驱动侧重入挂死）。超时只认一次：置标记后后续拷贝直接
//     降级，不再让每个回调线程都白等一秒；worker 后来真就绪时由 loop 清掉标记（自愈）。
bool WaitCopyWorkerReady()
{
    std::unique_lock<std::mutex> lock(Ctx().mtx);
    if (Ctx().ready) {
        return true;
    }
    if (Ctx().waitTimedOut) {
        return false;
    }
    const bool ok =
        Ctx().cv.wait_for(lock, std::chrono::milliseconds(COPY_WORKER_READY_TIMEOUT_MS), [] { return Ctx().ready; });
    if (!ok) {
        Ctx().waitTimedOut = true;
    }
    return ok;
}

// 实际做 D2H 的一次拷贝（须在有 context 的线程里执行）。
void* DoRtCopyToHost(const void* mem, uint64_t memSize)
{
    void* hostMem = nullptr;
    rtError_t rtRet = rtMallocHost(&hostMem, memSize, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtMallocHost failed, size: %lu, ret: 0x%X", memSize, rtRet);
        return nullptr;
    }
    // 方向固定 D2H：普通 HBM 地址是 device 语义；pcie-through 的 register 地址在驱动侧
    // 同样是 device 语义（H2H 会 107000），两类源都按 D2H 拷贝，对普通 host 地址等价无害。
    rtRet = rtMemcpy(hostMem, memSize, mem, memSize, RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtMemcpy(D2H) failed, ret: 0x%X", rtRet);
        DumpMemory::FreeHost(hostMem);
        return nullptr;
    }
    return hostMem;
}

} // namespace

int32_t DumpMemory::CheckDeviceMemory(int32_t deviceId, const void* addr)
{
    uint64_t* deviceAddr[1] = {static_cast<uint64_t*>(const_cast<void*>(addr))};
    rtMemInfo_t memInfo{};
    memInfo.addrInfo.addr = static_cast<uint64_t**>(deviceAddr);
    memInfo.addrInfo.cnt = 1;
    memInfo.addrInfo.memType = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_RSVD_TYPE;
    memInfo.addrInfo.flag = true;
    rtError_t ret = rtMemGetInfoByType(deviceId, RT_MEM_INFO_TYPE_ADDR_CHECK, &memInfo);
    if ((ret != RT_ERROR_NONE) || (memInfo.addrInfo.flag == false)) {
        IDE_LOGE(
            "Address[%p] is the valid address of device: %d, ret: %d, check flag: %u", addr, deviceId, ret,
            memInfo.addrInfo.flag);
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}

void* DumpMemory::CopyHostToHost(const void* hostMem, uint64_t memSize)
{
    if (hostMem == nullptr || memSize == 0UL) {
        IDE_LOGW("Input host mem is nullptr or size equal 0, ptr: %p, size: %lu", hostMem, memSize);
        return nullptr;
    }

    void* dstMem = nullptr;
    rtError_t rtRet = rtMallocHost(&dstMem, memSize, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMallocHost failed, ret: 0x%X", rtRet);
        return nullptr;
    }

    rtRet = rtMemcpy(dstMem, memSize, hostMem, memSize, RT_MEMCPY_HOST_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMemcpy failed, ret: 0x%X", rtRet);
        FreeHost(dstMem);
        return nullptr;
    }
    return dstMem;
}

void* DumpMemory::CopyPcieThroughToHost(const void* hostMem, uint64_t memSize)
{
    if (hostMem == nullptr || memSize == 0UL) {
        IDE_LOGW("Input host mem is nullptr or size equal 0, ptr: %p, size: %lu", hostMem, memSize);
        return nullptr;
    }
    // register 地址驱动侧是 device 语义，按 D2H 拷（H2H 会 107000）。
    return DoRtCopyToHost(hostMem, memSize);
}

void* DumpMemory::CopyHostToDevice(const void* hostMem, uint64_t memSize)
{
    if (hostMem == nullptr || memSize == 0) {
        IDE_LOGW("Input host mem is nullptr or size equal 0, ptr: %p, size: %lu", hostMem, memSize);
        return nullptr;
    }

    void* devMem = nullptr;
    rtError_t rtRet = rtMalloc(&devMem, memSize, RT_MEMORY_HBM, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMalloc failed, ret: 0x%X", rtRet);
        return nullptr;
    }

    rtRet = rtMemcpy(devMem, memSize, hostMem, memSize, RT_MEMCPY_HOST_TO_DEVICE);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMemcpy failed, ret: 0x%X", rtRet);
        FreeDevice(devMem);
        return nullptr;
    }
    return devMem;
}

void* DumpMemory::savedCtx_ = nullptr;
std::map<uint32_t, void*> DumpMemory::savedCtxs_;
std::mutex DumpMemory::savedCtxMtx_;

void DumpMemory::SaveCurrentContext()
{
    rtContext_t ctx = nullptr;
    const rtError_t rtRet = rtCtxGetCurrent(&ctx);
    if ((rtRet == RT_ERROR_NONE) && (ctx != nullptr)) {
        int32_t devId = -1;
        const bool hasDevId = (rtGetDevice(&devId) == RT_ERROR_NONE && devId >= 0);
        // 写持 savedCtxMtx_：user 线程插入与 worker 线程（Bind/Ensure）的并发 find
        // 构成数据竞争（map 插入 rebalance 时并发遍历 UB），与 pcieThroughRanges_ 同纪律。
        const std::lock_guard<std::mutex> lock(savedCtxMtx_);
        savedCtx_ = static_cast<void*>(ctx);
        // 按当前线程的 deviceId 分槽保存：worker 恢复时按请求的 deviceId 取对应设备
        // 的 context，避免多设备下绑定到其他设备（跨设备拷贝失败丢数据）。
        if (hasDevId) {
            savedCtxs_[static_cast<uint32_t>(devId)] = static_cast<void*>(ctx);
        }
    } else {
        IDE_LOGW("rtCtxGetCurrent in caller thread failed, ret: 0x%X", rtRet);
    }
    // 在这里（user 线程、非 HDC 回调）就把拷贝 worker 拉起来，
    // 使其可以在消息到来前完成 context 绑定；回调线程只做投递，不等待。
    StartCopyWorker();
    // 地址区间表不在此预热：判向消费点（拷贝 worker / 异常 dump 侧）所在线程均持有
    // context，首次判向按需查询即可（miss 现查、失败不记缓存，见查询实现）；且预查
    // 需指定 device id——多卡下会把当前线程 context 查到的区间记到错误键下。
}

// 确保**当前线程**有可用 context。整网（aclmdlExecute/GE）场景下，worker 线程启动时
// 绑定的 context 会失效（rtMallocHost 等全部 ErrCode=107002，拷贝失败走零填充占位）。
// 按「查→重设保存的 ctx→rtSetDevice 兜底」三级恢复。
bool DumpMemory::EnsureDeviceBound(int32_t hintDevId)
{
    // 快路径不能只看 context 非空：worker 单线程顺序处理，服务完 dev A 后线程仍持
    // A 的 context，下一个 dev B 任务会假命中"A 有 ctx"而在 A 的设备下执行
    // rtMallocHost/rtMemcpy（跨设备失败→零填充）。带显式 devId 时必须核对当前
    // 设备号一致才算命中。
    rtContext_t curCtx = nullptr;
    const bool hasCtx = (rtCtxGetCurrent(&curCtx) == RT_ERROR_NONE) && (curCtx != nullptr);
    // devId 只认调用方传入的本次请求快照：不再回退任何进程级共享提示（多请求线程并发时
    // 它是"最后到达者"，会把别卡号当成目标卡）。负值只表示调用点确实没有该信息。
    int32_t curDevId = -1;
    const bool hasCurDevId = (rtGetDevice(&curDevId) == RT_ERROR_NONE) && (curDevId >= 0);
    if (hasCtx && ((hintDevId < 0) || (hasCurDevId && (curDevId == hintDevId)))) {
        return true; // 有 ctx 且（无可比提示 或 当前设备即目标设备）
    }
    // 优先按请求 deviceId 取分槽 context：多设备下各设备各自保存的 context 才是
    // 拷贝地址所属设备的正确上下文；单设备下分槽即唯一槽。
    // 读持 savedCtxMtx_ 后拷出候选副本（快照法，与 IsPcieThroughAddr 同款）：
    // 只取 deviceId 分槽（不退兜底槽，见下方注释）；rtCtxSetCurrent 移到锁外。
    void* devSlotCtx = nullptr;
    {
        const std::lock_guard<std::mutex> lock(savedCtxMtx_);
        if (hintDevId >= 0) {
            const auto iter = savedCtxs_.find(static_cast<uint32_t>(hintDevId));
            if (iter != savedCtxs_.end()) {
                devSlotCtx = iter->second;
            }
        }
        // 分槽 miss 且带显式 devId 时不退兜底槽：兜底槽是"最后观测"的 context，
        // 大概率属于另一台设备——用它等于把跨卡错误从快路径挪到慢路径，没消除。
        // miss 直接走下方 rtSetDevice(hintDevId) 兜底（不依赖当前线程 ctx）。
    }
    if (devSlotCtx != nullptr) {
        if (rtCtxSetCurrent(static_cast<rtContext_t>(devSlotCtx)) == RT_ERROR_NONE) {
            IDE_LOGI("worker context rebound via saved ctx (devId hint %d).", hintDevId);
            return true;
        }
    }
    // 关键兜底：保存的 context 均为空或失效（SetDumpConfig 早于 aclrtSetDevice，取不到 ctx）。
    // 用 数据回传请求里带的 deviceId 直接 rtSetDevice（该接口不依赖当前线程已有 ctx）。
    int32_t devId = hintDevId;
    if (devId >= 0) {
        const rtError_t rtRet = rtSetDevice(devId);
        if (rtRet == RT_ERROR_NONE) {
            // rtSetDevice 只切设备号，不保证当前线程随之拿到目标卡的 context：worker 服务完
            // 卡 A 后线程仍持 A 的 context，此时切到卡 B 若 context 没跟着换，后续 D2H 会在
            // A 的 context 下读 B 的地址（跨卡读 → 落盘错乱），或 rtMallocHost 报 107002
            // （context is null → 写等长零占位 → 落盘全 0）。所以切完必须回验：context 非空
            // 且当前设备号回到 devId 才算绑定成功，否则按失败返回，由调用方走降级。
            rtContext_t fallbackCtx = nullptr;
            int32_t fallbackDevId = -1;
            const bool ctxOk = (rtCtxGetCurrent(&fallbackCtx) == RT_ERROR_NONE) && (fallbackCtx != nullptr);
            const bool devOk = (rtGetDevice(&fallbackDevId) == RT_ERROR_NONE) && (fallbackDevId == devId);
            if (ctxOk && devOk) {
                IDE_LOGI("worker context recovered via rtSetDevice(%d).", devId);
                return true;
            }
            IDE_LOGW(
                "rtSetDevice(%d) returned ok but current ctx/dev not switched (ctx=%p, devId=%d), treat as not bound.",
                devId, fallbackCtx, fallbackDevId);
        } else {
            IDE_LOGE("rtSetDevice(%d) failed, ret=0x%X.", devId, rtRet);
        }
    }
    void* lastCtx = nullptr;
    {
        const std::lock_guard<std::mutex> lock(savedCtxMtx_);
        lastCtx = savedCtx_;
    }
    IDE_LOGE("worker context recovery failed (savedCtx=%p, devIdHint=%d).", lastCtx, devId);
    return false;
}

void* DumpMemory::CopyDeviceToHost(const void* devMem, uint64_t memSize, int32_t devId)
{
    if (devMem == nullptr || memSize == 0) {
        IDE_LOGW("Input device mem is nullptr or size equal 0, ptr: %p, size: %lu", devMem, memSize);
        return nullptr;
    }
    if (g_inCopyWorker) {
        return DoRtCopyToHost(devMem, memSize); // 在 worker 内：本线程已绑定 context，直拷正确
    }
    // 调用线程不能直拷：它是 HDC 回调线程，rtMallocHost/rtMemcpy 会在驱动侧重入挂死。
    // 所以先把 worker 确保起来（幂等；fork 出的子进程里父进程的线程并不存在，atfork 已把
    // started/ready 复位，这里会重新拉起），再有界等待它就绪；等不到才按未就绪降级——由
    // 调用方按字节守恒写等长零占位（数据丢但进程活着）。正常时序下 worker 由
    // SaveCurrentContext 提前拉起，这里立即放行，不引入额外延迟。
    StartCopyWorker();
    if (!WaitCopyWorkerReady()) {
        IDE_LOGE("Copy worker not ready, degrade to zero placeholder, size: %lu.", memSize);
        return nullptr;
    }
    DevToHostTask task;
    task.devMem = devMem;
    task.memSize = memSize;
    // 设备快照：只认调用方透传的本请求真实 devId。负值表示老调用点确实没有设备信息，
    // 此时 worker 侧退"最后观测"的兜底槽——不走任何进程级共享提示，避免多线程并发投递
    // 不同设备时把别台卡的号当成目标卡。
    task.devId = devId;
    std::future<void*> fut = task.result.get_future(); // 先取 future 再入队：set_value 只能发生一次
    {
        const std::lock_guard<std::mutex> lock(Ctx().mtx);
        Ctx().queue.push_back(&task);
    }
    Ctx().cv.notify_one();
    return fut.get(); // 同步等待 worker 完成（与原 cv.wait 语义一致）
}

void* DumpMemory::CopyDeviceToHostEx(const void* devMem, uint64_t memSize)
{
    if (devMem == nullptr || memSize == 0UL) {
        IDE_LOGW("Input device mem is nullptr or size equal 0, ptr: %p, size: %lu", devMem, memSize);
        return nullptr;
    }

    void* hostMem = nullptr;
    rtError_t rtRet = rtMallocHost(&hostMem, memSize, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMallocHost failed, size: %lu, ret: 0x%X", memSize, rtRet);
        return nullptr;
    }

    rtRet = rtMemcpyEx(hostMem, memSize, devMem, memSize, RT_MEMCPY_DEVICE_TO_HOST);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtMemcpyEx failed, ret: 0x%X", rtRet);
        FreeHost(hostMem);
        return nullptr;
    }
    return hostMem;
}

void* DumpMemory::CopyDeviceToHostDirect(const void* devMem, uint64_t memSize)
{
    // 直拷变体：调用线程须持有 context（异常 dump 线程等），不依赖 worker 就绪。
    return DoRtCopyToHost(devMem, memSize);
}

void* DumpMemory::CopyTensorData(const void* src, uint64_t size, uint32_t devId, bool byWorker)
{
    // byWorker=true 的调用线程是 HDC 回调线程（无 context）：不判向。判向查询会调需
    // context 的 rtHostGetDevicePointerAddrRange（失败刷三连 ERROR，失败不缓存→逐分片重踩）；
    // 而判向结果不改变拷贝行为（worker 内两类源统一按 D2H，见 DoRtCopyToHost），跳过等价。
    // byWorker=false 的调用线程持有 context（异常 dump 直拷线程），判向决定拷贝入口。
    if (!byWorker) {
        if (DumpMemory::IsPcieThroughAddr(src, size, devId)) {
            return CopyPcieThroughToHost(src, size);
        }
        return CopyDeviceToHostDirect(src, size);
    }
    // 投递任务带 devId 快照：多线程并发投递不同设备时全局 hint 会互相覆盖，
    // worker 按任务快照绑设备（savedCtxs_ 分槽命中 / rtSetDevice 兜底）。
    // devId 透传：HDC 侧调用点的 devId 来自数据回传请求（每条请求自带），入队即本请求
    // 真实设备号，不再读全局 hint。
    return CopyDeviceToHost(src, size, static_cast<int32_t>(devId));
}

void DumpMemory::FreeHost(void*& hostMem)
{
    (void)rtFreeHost(hostMem);
    hostMem = nullptr;
}

void DumpMemory::FreeDevice(void*& devMem)
{
    (void)rtFree(devMem);
    devMem = nullptr;
}

// ===== 拷贝方向判定（正常 dump 判向与异常 dump 检测/拷贝共用） =====
// 缓存策略：**仅成功查到非空区间时缓存**，之后只读；查询失败/为空一律不记忆
// （aclInit 时机无 context，且注册可能晚于 aclInit，早记"不支持"会永久误判）。
// 并发纪律：pcieThroughRanges_ 的一切读写都持 pcieThroughMtx_——异常回调线程（检测链）
// 与落盘线程（拷贝判向）会并发到达，读侧不持锁时与写侧插入构成数据竞争（UB）。
// 快照法拷出区间副本后立即释放锁，判定在副本上做——临界区只有一次容器拷贝，
// 无 ioctl/长计算。
// 懒初始化：IsPcieThroughAddr 缓存缺失时自建（多路径共用判向，不能只靠单一入口建表）。
std::mutex DumpMemory::pcieThroughMtx_;
std::map<uint32_t, std::vector<PcieThroughAddrRange>> DumpMemory::pcieThroughRanges_;

namespace {
// pcie through 区间查询（rtHostGetDevicePointerAddrRange）查的是**当前线程 context 所属设备**
// 的区间，而本缓存按调用方传入的 devId 分表：两者不一致时，A 卡的区间会被记到 B 卡键下，
// 多卡下判向/能力探测错乱。查询前先用 rtGetDevice 校验对齐：
//  - 对齐：照旧查询并缓存；
//  - 取不到当前设备号（无 context）：跳过校验，交给原有失败分支——此时查询本身也会失败
//    （典型 107002），不会写入缓存；
//  - 不一致：不查询、不返回区间（调用方自然走保守/降级分支），并留一条 WARN（仅首次）。
bool PcieQueryDeviceAligned(uint32_t devId)
{
    int32_t curDevId = -1;
    if ((rtGetDevice(&curDevId) != RT_ERROR_NONE) || (curDevId < 0)) {
        return true;
    }
    if (static_cast<uint32_t>(curDevId) == devId) {
        return true;
    }
    // 每个缓存键各记一条：判向/能力探测是逐算子高频路径，同一不对齐组合
    // 的结论又长期不变，逐次告警会刷屏；但用进程级单个标志会让后续其它
    // 设备组合（如 ctx=1 对 key=3）全程无日志——它们同样在静默降级。
    constexpr size_t MAX_LOGGED_KEYS = 32U;
    static std::mutex loggedKeysMtx;
    static std::set<std::pair<int32_t, uint32_t>> loggedKeys;
    bool firstForThisKey = false;
    {
        const std::lock_guard<std::mutex> lock(loggedKeysMtx);
        if (loggedKeys.size() < MAX_LOGGED_KEYS) {
            firstForThisKey = loggedKeys.emplace(curDevId, devId).second;
        }
    }
    if (firstForThisKey) {
        IDE_LOGW(
            "Skip pcie through addr range query: current context device(%d) differs from cache key(%u), "
            "not cached to avoid recording another device's ranges under this key.",
            curDevId, devId);
    }
    return false;
}

// pcie through 查询失败的日志节流（同一个进程、同一类结论）。
// "查询成功但没有注册区间"是开 data dump 时的常见稳态：每个被 dump 的算子都会走一次
// 区间查询，结论始终不变，逐次打印会把日志刷满（同款日志每小时不多于 50 条的口径）。
// 这里只压日志、不压查询：查询本身很便宜（一次 ioctl），且"先 SetDumpConfig 再
// aclrtHostRegister"是正常时序，压掉查询会让新链路晚启用——那才是真正的行为变化。
bool ShouldLogPcieQueryFailure()
{
    constexpr uint64_t LOG_INTERVAL_MS = 60U * 1000U;
    static std::atomic<uint64_t> lastLogMs{0U};
    const uint64_t nowMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    uint64_t prevMs = lastLogMs.load(std::memory_order_relaxed);
    if ((prevMs != 0U) && ((nowMs - prevMs) < LOG_INTERVAL_MS)) {
        return false;
    }
    return lastLogMs.compare_exchange_strong(prevMs, nowMs, std::memory_order_relaxed);
}
} // namespace

// 驱动查询与区间构建（**不触缓存不加锁**，可在 pcieThroughMtx_ 临界区外执行）——
// 把 ioctl 关在临界区内会串行化并发首判，放大异常回调/落盘延迟。
// 返回 false = 查询失败/空（两种失败都不写缓存：107002 无 context / count=0 未注册
// 均为暂时态，留待持 context 时机重查；驱动确定性不支持置全局标记永久关闭）。
bool DumpMemory::QueryPcieThroughRanges(uint32_t devId, std::vector<PcieThroughAddrRange>& outRanges)
{
    // 驱动确定性不支持（ACL_ERROR_RT_FEATURE_NOT_SUPPORT = 207000，由 rt 层把
    // RT_ERROR_DRV_NOT_SUPPORT 转换而来）——与调用时机/是否注册无关，永久关闭，
    // 避免无 context 的回调线程每个 tensor 都白打一次 ioctl。
    if (g_pcieThroughUnsupported.load()) {
        return false;
    }
    // 弱符号未绑定（滞后 runtime 无此 API）：等价于驱动不支持，判向恒 false 走降级。不置永久关闭标记
    // （符号缺失属链接环境特性而非驱动确定性不支持）。
    if (rtHostGetDevicePointerAddrRange == nullptr) {
        return false;
    }
    // 查询按**当前线程 context 所属设备**执行，入参 devId 只是缓存键：不一致时不查、不缓存，
    // 避免把别的设备的区间记到本键下（多卡判向/能力探测错乱的根因）。
    if (!PcieQueryDeviceAligned(devId)) {
        return false; // 不对齐：不查、不缓存（调用方走并集兜底/降级）
    }
    // 两段式查询：先取 count，再按 count 取 range（rtHostGetDevicePointerAddrRange 语义）。
    uint32_t count = 0U;
    rtError_t rtRet = rtHostGetDevicePointerAddrRange(nullptr, &count);
    if (rtRet != RT_ERROR_NONE || count == 0U) {
        // 失败**不写缓存**——写空表等于把"这一时刻查不到"记成"该 devId 永远不支持"，
        // 永久误判（判向恒 false → pcie through tensor 走 D2H 拷贝失败 → 零填充占位）。
        // 两种失败都是暂时态：
        //  - ret 非 0（典型 107002 context is null）：SetDumpConfig 早于 aclrtSetDevice，
        //    aclInit 时机必然取不到 ctx，留待持 context 的下发路径重查；
        //  - count == 0：查询成功但用户可能尚未 aclrtHostRegister，随后会变为非 0。
        // 代价：未预热成功前每次判向多一次 ioctl（成功后即转为只读缓存）。
        if (rtRet == RT_PCIE_THROUGH_UNSUPPORTED) {
            g_pcieThroughUnsupported.store(true);
            IDE_LOGI("Pcie through addr range unsupported by driver, disable detection permanently, devId: %u.", devId);
            return false;
        }
        if (ShouldLogPcieQueryFailure()) {
            IDE_LOGI(
                "Query pcie through addr range count not ok or empty (not cached, will retry), devId: %u, "
                "ret: 0x%X, count: %u. Same conclusion is logged at most once per minute.",
                devId, rtRet, count);
        }
        return false;
    }
    std::vector<rtAddrRange> queryRanges(count);
    rtRet = rtHostGetDevicePointerAddrRange(queryRanges.data(), &count);
    if (rtRet != RT_ERROR_NONE) {
        // 同上游失败分支：不写缓存，留给持 context 的时机重查。级别对齐 LOGI——两分支
        // 处理/后果完全一致，且 SetDumpConfig 早于 aclrtSetDevice 的正常启动时序必然命中，
        // ERROR 会让每次首启都产错误级日志，巡检按 ERROR 收集即成误报。
        if (ShouldLogPcieQueryFailure()) {
            IDE_LOGI(
                "Query pcie through addr range ret not ok (not cached, will retry), devId: %u, ret: 0x%X.", devId,
                rtRet);
        }
        return false;
    }
    outRanges.reserve(count);
    for (uint32_t i = 0U; i < count; i++) {
        auto start = reinterpret_cast<uintptr_t>(queryRanges[i].startAddr);
        auto end = reinterpret_cast<uintptr_t>(queryRanges[i].endAddr);
        if (start >= end) {
            IDE_LOGW("Invalid pcie through addr range %u, start: 0x%lx, end: 0x%lx.", i, start, end);
            continue;
        }
        outRanges.push_back(PcieThroughAddrRange{start, end});
    }
    return !outRanges.empty();
}

// 懒初始化（**调用方持 pcieThroughMtx_** 的契约保留——现仅 GetPcieThroughAddrRanges
// 单点使用）：缓存命中即只读；miss 时查询在本函数体内执行。Get 是低频控制路径，
// 锁内查询可接受；高频判定路径 IsPcieThroughAddr 已改为双检（miss 时锁外查询），
// 不再经过本函数。
bool DumpMemory::InitPcieThroughAddrRanges(uint32_t devId)
{
    auto iter = pcieThroughRanges_.find(devId);
    if (iter != pcieThroughRanges_.end()) {
        // 已缓存：仅"成功查到非空区间"才会写入，故此处必非空返回 true；
        // 保留空列表防御分支（防止未来新增写入口后语义漂移）。
        return !iter->second.empty();
    }
    std::vector<PcieThroughAddrRange> ranges;
    if (!QueryPcieThroughRanges(devId, ranges)) {
        return false;
    }
    pcieThroughRanges_[devId] = std::move(ranges);
    return !pcieThroughRanges_[devId].empty();
}

bool DumpMemory::GetPcieThroughAddrRanges(uint32_t devId, const std::vector<PcieThroughAddrRange>*& ranges)
{
    ranges = nullptr;
    std::lock_guard<std::mutex> lock(pcieThroughMtx_);
    if (!InitPcieThroughAddrRanges(devId)) {
        return false;
    }
    ranges = &pcieThroughRanges_[devId];
    return true;
}

// 判定入口：锁内快照 → miss 时锁外查询双检回填 → 副本上判定。
// 调用方显式传 devId；PCIE_THROUGH_ANY_DEVICE 哨兵表达并集语义。
bool DumpMemory::IsPcieThroughAddr(const void* addr, uint64_t size, uint32_t devId)
{
    if (addr == nullptr || size == 0UL) {
        return false;
    }
    const auto addrVal = reinterpret_cast<uintptr_t>(addr);
    const uint64_t endVal = static_cast<uint64_t>(addrVal) + size;
    // 快照法 + 双检：锁内只做查找与容器拷贝（无 ioctl/长计算），消除并发遍历 vs
    // 插入 rebalance 的 UB；缓存 miss 时**释放锁**执行驱动查询，成功后再加锁复查
    // 写入（另一线程可能已并发建表，复查命中即直接用），避免 ioctl 串行化并发首判。
    std::vector<PcieThroughAddrRange> snapshot;
    {
        std::lock_guard<std::mutex> lock(pcieThroughMtx_);
        auto iter = (devId == PCIE_THROUGH_ANY_DEVICE) ? pcieThroughRanges_.end() : pcieThroughRanges_.find(devId);
        if (iter != pcieThroughRanges_.end()) {
            snapshot = iter->second; // 指定设备：只拷该设备的区间表（多卡不并集）
        }
    }
    if (snapshot.empty() && devId != PCIE_THROUGH_ANY_DEVICE) {
        // 本设备无缓存：锁外现查（失败不记忆，留待持 context 时机重查）。底层查询
        // 按当前线程 context 的设备执行，devId 入参仅作缓存键——不预建其他设备的表：
        // 多设备下会把当前 context 的区间记到错误键下。
        std::vector<PcieThroughAddrRange> queried;
        if (QueryPcieThroughRanges(devId, queried)) {
            // 双检复查：并发线程可能已建表，复查命中以缓存为准；仍未命中才写入。
            std::lock_guard<std::mutex> lock(pcieThroughMtx_);
            auto iter = pcieThroughRanges_.find(devId);
            if (iter == pcieThroughRanges_.end()) {
                pcieThroughRanges_[devId] = std::move(queried);
            }
            snapshot = pcieThroughRanges_[devId];
        } else {
            // 查询失败/时机未到：并集兜底，宁可保守判 pcie through（失败退化零占位）
            // 也不漏判。
            std::lock_guard<std::mutex> lock(pcieThroughMtx_);
            for (const auto& dev : pcieThroughRanges_) {
                if (!dev.second.empty()) {
                    snapshot.insert(snapshot.end(), dev.second.begin(), dev.second.end());
                }
            }
        }
    } else if (snapshot.empty()) {
        // ANY 哨兵：按全部已缓存区间并集（快照已在上方锁内取得；空表即空判定）
        std::lock_guard<std::mutex> lock(pcieThroughMtx_);
        for (const auto& dev : pcieThroughRanges_) {
            if (!dev.second.empty()) {
                snapshot.insert(snapshot.end(), dev.second.begin(), dev.second.end());
            }
        }
    }
    for (const auto& range : snapshot) {
        // 区间相交判定：[addr, addr+size) 与 [start, end) 有重叠即命中。
        // 不变量（由 QueryPcieThroughRanges 的对齐守卫立保）：表内区间必属于该键所指的设备；
        // 查询设备与缓存键不一致时根本不建表，因此不会出现“表里存着别的设备的区间”。
        if ((addrVal < range.endAddr) && (endVal > range.startAddr)) {
            return true;
        }
    }
    return false;
}

#if defined(__ADUMP_LLT) || defined(__IDE_UT)
// 仅 UT 使用：模拟 fork 后子进程的 worker 状态——子进程里父进程的线程并不存在，
// atfork 子回调把 started/ready 复位并清空队列。直接 fork 的用例在流水线上无法离线
// 验证（子进程会卡在等待上直到 alarm 结束），改用这个入口复现同样的复位，
// 再断言其后首个拷贝能自己把 worker 重新拉起来并成功。
void DumpMemory::ResetCopyWorkerForTest()
{
    const std::lock_guard<std::mutex> lock(Ctx().mtx);
    Ctx().queue.clear();
    Ctx().started = false;
    Ctx().ready = false;
    Ctx().waitTimedOut = false;
}

#endif

} // namespace Adx