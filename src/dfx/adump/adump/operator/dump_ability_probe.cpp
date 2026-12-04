/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "dump_ability_probe.h"
#include <atomic>
#include <chrono>
#include <vector>
#include "runtime/rt.h"
#include "runtime/mem.h"
#include "runtime/stream.h"
#include "rts/rts_kernel.h"
#include "adump_pub.h"
#include "dump_memory.h"
#include "log/adx_log.h"

namespace Adx {
namespace {
constexpr uint16_t ADUMP_MODULE_NAME_U16 = static_cast<uint16_t>(IDEDD);
// 进程级三态缓存：未探测 / 支持 / 不支持
enum : uint8_t {
    PROBE_STATE_UNPROBED = 0U,
    PROBE_STATE_SUPPORTED = 1U,
    PROBE_STATE_UNSUPPORTED = 2U,
};
std::atomic<uint8_t> g_newPathState{PROBE_STATE_UNPROBED};
std::atomic<uint8_t> g_probeFailTimes{0U};
// 探针 kernel 名：aicpu 框架内置 TS kernel（见 aicpu_sched 的 CheckSupportedTsKernel）。
constexpr char PROBE_KERNEL_NAME[] = "CheckKernelSupported";
// 待查 kernel 名：**必须带 "tsKernel:" 前缀**。aicpu 侧 CheckKernelSupported 用该前缀分流——
// 带前缀查 TS kernel 注册表（HwTsKernelRegister），裸名查算子注册表（OperatorKernelRegister，
// 只登记 KERNEL_ACTIVE_MODEL 等控制流处理器）。dump 算子登记在 TS 表，故裸名会恒返回 21001。
constexpr char TARGET_KERNEL_NAME[] = "tsKernel:DumpDataInfoWithId";
// aicpu 侧 CheckSupportedTsKernel::Compute 把 CheckKernelSupported(kernelName) 的返回值写入结果地址：
// 0 = 已注册；其余（未注册时为 AICPU_SCHEDULE_ERROR_PARAMETER_NOT_VALID = 21001）= 未注册。
constexpr uint32_t AICPU_KERNEL_SUPPORTED = 0U;
// 结果初值：用于区分"kernel 未执行/未写结果"与"kernel 回答 0"。
constexpr uint32_t PROBE_RESULT_INIT = 0xFFFFFFFFU;
// 探测动作自身失败（非"未注册"结论）的最大重试次数，防止每次算子下发都付一次同步探测开销。
constexpr uint8_t MAX_PROBE_FAIL_TIMES = 3U;
// 第一层（pcie through 地址区间）判负后的静默窗口：这段时间内不再重复查询驱动。
// 未注册 host 内存是开 data dump 时的常见稳态，"查询成功但 count=0" 的结论在这一窗口内
// 不会变；而本接口在逐算子下发路径上，不设窗口就是每个算子一次 ioctl。
// 窗口取 1 秒而不是更长：用户"先 SetDumpConfig 再 aclrtHostRegister"是正常时序，
// 窗口越长时间越长才启用新链路；1 秒既能把一次下发风暴里的查询压到常数次，
// 又把启用延迟控制在用户不可感知的量级（期间按能力未就绪走老算子，不丢数据）。
constexpr uint64_t PROBE_NEGATIVE_QUIET_MS = 1000U;
// 上次"第一层判负"的时刻（steady clock 毫秒）。0 = 没有判负记录。
std::atomic<uint64_t> g_layerOneNegativeAtMs{0U};
// 静默窗口长度（可被 UT 改小以验证窗口过期后重新查询）。
std::atomic<uint64_t> g_negativeQuietMs{PROBE_NEGATIVE_QUIET_MS};

// 与 pkg_inc/aicpu_sched/aicpu_schedule/aicpusd_info.h 的 CheckKernelSupportedConfig 布局一致
// （该结构带 __attribute__((packed))，24 字节）。此处用 pack(4)：uint64_t 按 4 字节对齐即可满足
// packed 的紧凑布局——kernelNameAddr(0..7) / kernelNameLen(8..11) / checkResultAddr(12..19) /
// checkResultLen(20..23)，合计 24；若误用 pack(8) 会因 checkResultAddr 强制 8 对齐而膨胀到 32 字节，
// static_assert 会挡住。不直接 include 该头：它会把 aicpu_sched 内部类型一并引入，
// 而本处只需要这一个纯数据契约。
#pragma pack(push, 4)
struct CheckKernelSupportedConfig {
    uint64_t kernelNameAddr;  // device 上 kernelName 字符串地址
    uint32_t kernelNameLen;   // kernelName 长度（不含结尾 0）
    uint64_t checkResultAddr; // device 上 4 字节结果地址
    uint32_t checkResultLen;  // 结果长度，固定 sizeof(uint32_t)
};
#pragma pack(pop)
static_assert(sizeof(CheckKernelSupportedConfig) == 24U, "CheckKernelSupportedConfig must be 24 bytes (packed)");

// 探测资源的统一释放：任何返回路径（含中途失败）都经析构执行，避免分支里重复写释放逻辑。
struct ProbeResourceGuard {
    ProbeResourceGuard(void*& devName, void*& devResult, rtStream_t& stm)
        : devName_(devName), devResult_(devResult), stm_(stm)
    {}
    ~ProbeResourceGuard()
    {
        if (devName_ != nullptr) {
            (void)rtFree(devName_);
            devName_ = nullptr;
        }
        if (devResult_ != nullptr) {
            (void)rtFree(devResult_);
            devResult_ = nullptr;
        }
        if (stm_ != nullptr) {
            (void)rtStreamDestroy(stm_);
            stm_ = nullptr;
        }
    }
    ProbeResourceGuard(const ProbeResourceGuard&) = delete;
    ProbeResourceGuard& operator=(const ProbeResourceGuard&) = delete;

private:
    void*& devName_;
    void*& devResult_;
    rtStream_t& stm_;
};
} // namespace

bool DumpAbilityProbe::ProbeAicpuDumpKernelWithId(uint32_t deviceId, ProbeResult& result)
{
    result.queryResult = PROBE_RESULT_INIT;
    result.probeRet = RT_ERROR_NONE;

    rtStream_t stm = nullptr;
    void* devName = nullptr;
    void* devResult = nullptr;
    const ProbeResourceGuard guard(devName, devResult, stm);

    // ① 临时流：只用一次，用完销毁。**不能用用户算子流**——探针 kernel 在老固件上可能不存在，
    //    其失败任务会留在流里，导致该流后续算子异常；独立流销毁即隔离。
    //    也**不能用 CP 处理流（RT_STREAM_CP_PROCESS_USE）**：该流不接受
    //    rtCpuKernelLaunchWithFlag 下发（"Stream flags value 2048 is not supported"），
    //    且失败任务会连带拖垮 aicpu 调度（同进程后续算子 sync/执行失败）。
    //    用普通流。
    rtError_t ret = rtStreamCreate(&stm, 0);
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Create stream for dump ability probe failed, ret: 0x%X, devId: %u.", ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    const uint32_t nameLen = static_cast<uint32_t>(sizeof(TARGET_KERNEL_NAME) - 1U);
    const uint32_t resultLen = static_cast<uint32_t>(sizeof(uint32_t));
    ret = rtMalloc(&devName, static_cast<uint64_t>(nameLen), RT_MEMORY_HBM, ADUMP_MODULE_NAME_U16);
    if (ret == RT_ERROR_NONE) {
        ret = rtMalloc(&devResult, static_cast<uint64_t>(resultLen), RT_MEMORY_HBM, ADUMP_MODULE_NAME_U16);
    }
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Malloc for dump ability probe failed, ret: 0x%X, devId: %u.", ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    // ② 名字与结果初值下发到 device
    const uint32_t initResult = PROBE_RESULT_INIT;
    ret = rtMemcpy(
        devName, static_cast<uint64_t>(nameLen), TARGET_KERNEL_NAME, static_cast<uint64_t>(nameLen),
        RT_MEMCPY_HOST_TO_DEVICE);
    if (ret == RT_ERROR_NONE) {
        ret = rtMemcpy(
            devResult, static_cast<uint64_t>(resultLen), &initResult, static_cast<uint64_t>(resultLen),
            RT_MEMCPY_HOST_TO_DEVICE);
    }
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Copy probe params to device failed, ret: 0x%X, devId: %u.", ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    // ③ 下发探针 kernel。参数留在 host 侧（isNoNeedH2DCopy=0，由 runtime 拷入 device），
    //    与 runtime 内部实现的差异仅在此处（内部用 device 侧参数 + isNoNeedH2DCopy=1），二者等价。
    CheckKernelSupportedConfig cfg = {};
    cfg.kernelNameAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(devName));
    cfg.kernelNameLen = nameLen;
    cfg.checkResultAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(devResult));
    cfg.checkResultLen = resultLen;

    rtArgsEx_t argsInfo = {};
    argsInfo.args = static_cast<void*>(&cfg);
    argsInfo.argsSize = static_cast<uint32_t>(sizeof(cfg));
    argsInfo.isNoNeedH2DCopy = 0U;

    ret = rtCpuKernelLaunchWithFlag(nullptr, PROBE_KERNEL_NAME, 1U, &argsInfo, nullptr, stm, 0U);
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Launch %s failed, ret: 0x%X, devId: %u.", PROBE_KERNEL_NAME, ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    // ④ 同步：launch 对不存在的 kernel 同样返回成功（任务异步进流），真实结果只能在此暴露。
    ret = rtStreamSynchronize(stm);
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Synchronize optional dump probe kernel failed, ret: 0x%X, devId: %u.", ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    // ⑤ 取回结果
    uint32_t queryResult = PROBE_RESULT_INIT;
    ret = rtMemcpy(
        &queryResult, static_cast<uint64_t>(resultLen), devResult, static_cast<uint64_t>(resultLen),
        RT_MEMCPY_DEVICE_TO_HOST);
    if (ret != RT_ERROR_NONE) {
        IDE_LOGW("Read probe result failed, ret: 0x%X, devId: %u.", ret, deviceId);
        result.probeRet = ret;
        return false;
    }

    result.queryResult = queryResult;
    IDE_LOGI(
        "Probe %s on device %u, query result: %u (0 means registered).", TARGET_KERNEL_NAME, deviceId, queryResult);
    return true;
}

bool DumpAbilityProbe::IsNewDumpPathSupported()
{
    const uint8_t cached = g_newPathState.load(std::memory_order_acquire);
    if (cached != PROBE_STATE_UNPROBED) {
        return cached == PROBE_STATE_SUPPORTED;
    }

    // 本接口在算子下发路径（OperatorDumper::TryLaunchDumpKernelWithId）调用，该线程已持 device context。
    int32_t deviceId = 0;
    const rtError_t ret = rtGetDevice(&deviceId);
    if (ret != RT_ERROR_NONE || deviceId < 0) {
        // 时机问题（设备上下文未就绪），不缓存结论，允许后续重试。
        IDE_LOGW("Get device for dump ability probe failed, ret: 0x%X, devId: %d.", ret, deviceId);
        return false;
    }

    // 第一层：host <-> drv —— pcie through 地址区间查询可用性（判向正确性的前提）。
    // 结论本身不永久缓存（用户可能稍后才 aclrtHostRegister），但判负后进入静默窗口：
    // 窗口内直接按"未就绪"返回，不再付一次 rtHostGetDevicePointerAddrRange 的 ioctl。
    const uint64_t nowMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    const uint64_t negativeAtMs = g_layerOneNegativeAtMs.load(std::memory_order_relaxed);
    if ((negativeAtMs != 0U) && ((nowMs - negativeAtMs) < g_negativeQuietMs.load(std::memory_order_relaxed))) {
        IDE_LOGD(
            "Pcie through addr range still not ready (queried %llu ms ago), keep legacy dump op (devId: %d).",
            static_cast<unsigned long long>(nowMs - negativeAtMs), deviceId);
        return false;
    }
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    if (!DumpMemory::GetPcieThroughAddrRanges(static_cast<uint32_t>(deviceId), ranges)) {
        // 降为 DEBUG：本层不永久缓存结论，"没注册 host 内存"的常见稳态下每个算子下发都会
        // 走到这里，INFO 级会把日志刷满（查询失败的原因已由 dump_memory 侧按分钟节流记录）。
        IDE_LOGD("Pcie through addr range not ready, keep legacy dump op (devId: %d).", deviceId);
        g_layerOneNegativeAtMs.store(nowMs, std::memory_order_relaxed);
        return false;
    }
    g_layerOneNegativeAtMs.store(0U, std::memory_order_relaxed); // 第一层通过：清掉判负记录

    // 第二层：host <-> aicpu —— 新 dump 算子是否已作为 TS kernel 注册（下发可执行性的前提）。
    ProbeResult probeResult{};
    if (!ProbeAicpuDumpKernelWithId(static_cast<uint32_t>(deviceId), probeResult)) {
        const uint8_t failTimes = static_cast<uint8_t>(g_probeFailTimes.fetch_add(1U) + 1U);
        if (failTimes >= MAX_PROBE_FAIL_TIMES) {
            g_newPathState.store(PROBE_STATE_UNSUPPORTED, std::memory_order_release);
            IDE_LOGW("Dump ability probe unavailable after %u attempts, treat new path unsupported.", failTimes);
        }
        return false;
    }

    const bool supported = (probeResult.queryResult == AICPU_KERNEL_SUPPORTED);
    g_newPathState.store(supported ? PROBE_STATE_SUPPORTED : PROBE_STATE_UNSUPPORTED, std::memory_order_release);
    if (!supported) {
        // 典型值 21001（AICPU_SCHEDULE_ERROR_PARAMETER_NOT_VALID）：旧固件未注册该 kernel。
        IDE_LOGI(
            "aicpu kernel %s not registered (query result: %u), keep legacy dump op.", TARGET_KERNEL_NAME,
            probeResult.queryResult);
    }
    return supported;
}

bool DumpAbilityProbe::IsProbeCached()
{
    return g_newPathState.load(std::memory_order_acquire) != PROBE_STATE_UNPROBED;
}

void DumpAbilityProbe::ResetCacheForTest()
{
    g_newPathState.store(PROBE_STATE_UNPROBED, std::memory_order_release);
    g_probeFailTimes.store(0U, std::memory_order_release);
    g_layerOneNegativeAtMs.store(0U, std::memory_order_relaxed);
    g_negativeQuietMs.store(PROBE_NEGATIVE_QUIET_MS, std::memory_order_relaxed);
}

void DumpAbilityProbe::SetNegativeQuietForTest(uint64_t quietMs)
{
    g_negativeQuietMs.store(quietMs, std::memory_order_relaxed);
}
} // namespace Adx
