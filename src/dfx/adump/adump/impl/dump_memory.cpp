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
#include <deque>
#include <future>
#include <mutex>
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
};

CopyWorkerCtx& Ctx()
{
    static CopyWorkerCtx* ctx = new CopyWorkerCtx();
    return *ctx;
}

// D2H 拷贝唯一原语（所有调用方共用，避免多份同构实现漂移）——
// 分配 host 缓冲 + rtMemcpy(D2H) + 失败释放返回 nullptr。
void* DoRtCopyToHost(const void* mem, uint64_t memSize);

void CopyWorkerLoop()
{
    DumpMemory::BindCurrentThreadDevice(); // 自有线程内设置 context 是安全的
    {
        const std::lock_guard<std::mutex> lock(Ctx().mtx);
        Ctx().ready = true;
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
                        "D2H copy retry after rebinding context succeeded, size=%llu bytes.",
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

bool IsCopyWorkerReady()
{
    const std::lock_guard<std::mutex> lock(Ctx().mtx);
    return Ctx().ready;
}

// 实际做 D2H 的一次拷贝（须在有 context 的线程里执行）。
void* DoRtCopyToHost(const void* mem, uint64_t memSize)
{
    void* hostMem = nullptr;
    rtError_t rtRet = rtMallocHost(&hostMem, memSize, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("Call rtMallocHost failed, size: %lu bytes, ret: 0x%X", memSize, rtRet);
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

DeviceAddrCheckResult DumpMemory::CheckDeviceAddr(int32_t deviceId, const void* addr)
{
    uint64_t* deviceAddr[1] = {static_cast<uint64_t*>(const_cast<void*>(addr))};
    rtMemInfo_t memInfo{};
    memInfo.addrInfo.addr = static_cast<uint64_t**>(deviceAddr);
    memInfo.addrInfo.cnt = 1;
    memInfo.addrInfo.memType = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_RSVD_TYPE;
    memInfo.addrInfo.flag = true;
    const rtError_t ret = rtMemGetInfoByType(deviceId, RT_MEM_INFO_TYPE_ADDR_CHECK, &memInfo);
    if (ret == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
        IDE_LOGD(
            "Device %d does not support addr check, skip the check and copy data directly, ret: 0x%X, addr: %p.",
            deviceId, static_cast<uint32_t>(ret), addr);
        return DeviceAddrCheckResult::kNotSupported;
    }
    if ((ret != RT_ERROR_NONE) || (memInfo.addrInfo.flag == false)) {
        IDE_LOGE(
            "Address[%p] is the valid address of device: %d, ret: %d, check flag: %u", addr, deviceId,
            static_cast<int32_t>(ret), memInfo.addrInfo.flag);
        return DeviceAddrCheckResult::kInvalid;
    }
    return DeviceAddrCheckResult::kValid;
}

int32_t DumpMemory::CheckDeviceMemory(int32_t deviceId, const void* addr)
{
    const DeviceAddrCheckResult checkResult = CheckDeviceAddr(deviceId, addr);
    if (checkResult == DeviceAddrCheckResult::kNotSupported) {
        return ADUMP_SUCCESS;
    }
    if (checkResult == DeviceAddrCheckResult::kInvalid) {
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}

void* DumpMemory::CopyHostToHost(const void* hostMem, uint64_t memSize)
{
    if (hostMem == nullptr || memSize == 0UL) {
        IDE_LOGW("Input host mem is nullptr or size is 0, ptr: %p, size: %lu bytes", hostMem, memSize);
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
        IDE_LOGW("Input host mem is nullptr or size is 0, ptr: %p, size: %lu bytes", hostMem, memSize);
        return nullptr;
    }
    // register 地址驱动侧是 device 语义，按 D2H 拷（H2H 会 107000）。
    return DoRtCopyToHost(hostMem, memSize);
}

void* DumpMemory::CopyHostToDevice(const void* hostMem, uint64_t memSize)
{
    if (hostMem == nullptr || memSize == 0) {
        IDE_LOGW("Input host mem is nullptr or size is 0, ptr: %p, size: %lu bytes", hostMem, memSize);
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
std::atomic<int32_t> DumpMemory::g_deviceIdHint{-1};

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

void DumpMemory::BindCurrentThreadDevice()
{
    // 优先取请求 deviceId 的分槽 context（多设备正确性），miss 时退兜底槽。
    // 读持 savedCtxMtx_ 后拷出副本（快照法，与 IsPcieThroughAddr 同款）：并发插入的
    // 写侧可能正在 rebalance，锁外 find 是 UB；临界区内只拷指针，rt 调用在锁外。
    const int32_t hintDevId = g_deviceIdHint.load();
    void* ctxToBind = nullptr;
    {
        const std::lock_guard<std::mutex> lock(savedCtxMtx_);
        if (hintDevId >= 0) {
            const auto iter = savedCtxs_.find(static_cast<uint32_t>(hintDevId));
            if (iter != savedCtxs_.end()) {
                ctxToBind = iter->second;
            }
        }
        if (ctxToBind == nullptr) {
            ctxToBind = savedCtx_;
        }
    }
    if (ctxToBind == nullptr) {
        return;
    }
    const rtError_t rtRet = rtCtxSetCurrent(static_cast<rtContext_t>(ctxToBind));
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGW("rtCtxSetCurrent in dump copy thread failed, ret: 0x%X", rtRet);
    }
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
    if (hintDevId < 0) { // 兼容无快照调用点：退全局 hint
        hintDevId = g_deviceIdHint.load();
    }
    int32_t curDevId = -1;
    const bool hasCurDevId = (rtGetDevice(&curDevId) == RT_ERROR_NONE) && (curDevId >= 0);
    if (hasCtx && ((hintDevId < 0) || (hasCurDevId && (curDevId == hintDevId)))) {
        return true; // 有 ctx 且（无可比提示 或 当前设备即目标设备）
    }
    // 优先按请求 deviceId 取分槽 context：多设备下各设备各自保存的 context 才是
    // 拷贝地址所属设备的正确上下文；单设备下分槽即唯一槽。
    // 读持 savedCtxMtx_ 拷出候选副本（快照法同 BindCurrentThreadDevice）：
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
            IDE_LOGI("worker context recovered via rtSetDevice(%d).", devId);
            return true;
        }
        IDE_LOGE("rtSetDevice(%d) failed, ret=0x%X.", devId, rtRet);
    }
    void* lastCtx = nullptr;
    {
        const std::lock_guard<std::mutex> lock(savedCtxMtx_);
        lastCtx = savedCtx_;
    }
    IDE_LOGE("worker context recovery failed (savedCtx=%p, devIdHint=%d).", lastCtx, devId);
    return false;
}

void DumpMemory::SetDeviceIdHint(int32_t devId) { g_deviceIdHint.store(devId); }

void* DumpMemory::CopyDeviceToHost(const void* devMem, uint64_t memSize, int32_t devId)
{
    if (devMem == nullptr || memSize == 0) {
        IDE_LOGW("Input device mem is nullptr or size is 0, ptr: %p, size: %lu bytes", devMem, memSize);
        return nullptr;
    }
    // worker 未就绪：此时调用线程是 HDC 回调线程，直拷（rtMallocHost/rtMemcpy）会在驱动侧
    // 重入挂死——宁可本条拷贝失败，由调用方按字节守恒写等长零占位降级（数据丢但进程活着）。
    // 正常时序下 worker 由 SaveCurrentContext（SetDumpConfig/算子下发路径）先行拉起，
    // 到达本分支意味着 worker 创建失败或意外退出，属异常态。
    if (!IsCopyWorkerReady()) {
        IDE_LOGE("Copy worker not ready, degrade to zero placeholder, size: %lu.", memSize);
        return nullptr;
    }
    DevToHostTask task;
    task.devMem = devMem;
    task.memSize = memSize;
    // 设备快照：优先调用方透传的本请求真实 devId（多线程并发投递不同设备时，进程级
    // 全局 hint 会被后到者覆盖，读全局可能拿到别台卡的号）；仅在未提供（负值）时回退
    // 全局 hint（老调用点无 devId 信息）。worker 按快照恢复对应设备的 context。
    task.devId = (devId >= 0) ? devId : g_deviceIdHint.load();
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
        IDE_LOGW("Input device mem is nullptr or size is 0, ptr: %p, size: %lu bytes", devMem, memSize);
        return nullptr;
    }

    void* hostMem = nullptr;
    rtError_t rtRet = rtMallocHost(&hostMem, memSize, ADUMP_MODULE_NAME_U16);
    if (rtRet != RT_ERROR_NONE) {
        IDE_LOGE("rtMallocHost failed, size: %lu bytes, ret: 0x%X", memSize, rtRet);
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

// 驱动查询与区间构建（**不触缓存不加锁**，可在 pcieThroughMtx_ 临界区外执行）——
// 把 ioctl 关在临界区内会串行化并发首判，放大异常回调/落盘延迟。
// 返回 false = 查询失败/空（两种失败都不写缓存：107002 无 context / count=0 未注册
// 均为暂时态，留待持 context 时机重查；驱动确定性不支持置全局标记永久关闭）。
bool DumpMemory::QueryPcieThroughRanges(uint32_t devId, std::vector<PcieThroughAddrRange>& outRanges)
{
    // 驱动确定性不支持（ACL_ERROR_RT_FEATURE_NOT_SUPPORT = 207000）——与调用时机/是否注册无关，
    // 永久关闭，避免无 context 的回调线程每个 tensor 都白打一次 ioctl。
    if (g_pcieThroughUnsupported.load()) {
        return false;
    }
    // 弱符号未绑定（滞后 runtime 无此 API）：等价于驱动不支持，判向恒 false 走降级。不置永久关闭标记
    // （符号缺失属链接环境特性而非驱动确定性不支持）。
    if (rtHostGetDevicePointerAddrRange == nullptr) {
        return false;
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
        if (rtRet == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
            g_pcieThroughUnsupported.store(true);
            IDE_LOGI("Pcie through addr range unsupported by driver, disable detection permanently, devId: %u.", devId);
            return false;
        }
        IDE_LOGI(
            "Query pcie through addr range count not ok or empty (not cached, will retry), devId: %u, "
            "ret: 0x%X, count: %u.",
            devId, rtRet, count);
        return false;
    }
    std::vector<rtAddrRange> queryRanges(count);
    rtRet = rtHostGetDevicePointerAddrRange(queryRanges.data(), &count);
    if (rtRet != RT_ERROR_NONE) {
        // 同上游失败分支：不写缓存，留给持 context 的时机重查。级别对齐 LOGI——两分支
        // 处理/后果完全一致，且 SetDumpConfig 早于 aclrtSetDevice 的正常启动时序必然命中，
        // ERROR 会让每次首启都产错误级日志，巡检按 ERROR 收集即成误报。
        IDE_LOGI(
            "Query pcie through addr range ret not ok (not cached, will retry), devId: %u, ret: 0x%X.", devId, rtRet);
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
        // 缓存按 devId 分表，但表内区间来自"查询时刻的 context 设备"——调用线程
        // context 与 devId 不对齐时表内容可能属于其他设备（见上注释）。
        if ((addrVal < range.endAddr) && (endVal > range.startAddr)) {
            return true;
        }
    }
    return false;
}

} // namespace Adx