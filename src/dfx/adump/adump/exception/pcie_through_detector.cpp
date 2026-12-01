/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "pcie_through_detector.h"
#include <securec.h>
#include <algorithm>
#include "dump_memory.h"
#include "log/adx_log.h"

namespace Adx {
namespace {
// 提示语字面值（跨仓识别契约，按定稿字面输出，不得改动）。
constexpr const char* PCIE_THROUGH_HINT_FORMAT =
    "[Dump][Exception] %s failed to access the host memory through PCIe. You can enable the environment "
    "variable OP_PCIE_THROUGH_ACCESS_HOST_MEM_CHECK_ENABLE to enable the address check for the PCIe "
    "through feature.";

} // namespace

// 条件②的判定面收敛在平台注册表（ExceptionDumpInterface::IsMemAccessError）：
// V100 位表在 CloudV2Exception、V200 位表在 CloudV4Exception（V5/V6 继承）。
// 名单外平台未注册 → Manager 返回 nullptr → 不判（与旧白名单"名单外一律 false"同口径）。
bool PcieThroughDetector::IsMemAccessErrorByPlatform(const uint32_t (&errReg)[RT_ERR_REG_NUMS])
{
    return IsMemAccessErrorByPlatform(ExceptionDumpManager::Get(), errReg);
}

bool PcieThroughDetector::IsMemAccessErrorByPlatform(
    const ExceptionDumpInterface* plat, const uint32_t (&errReg)[RT_ERR_REG_NUMS])
{
    if (plat == nullptr) {
        return false; // 平台未注册该域/平台类型取不到：不判（检测失败的最坏后果是"没有提示"）
    }
    return plat->IsMemAccessError(errReg);
}

bool PcieThroughDetector::HasPcieThroughTensor(
    uint32_t deviceId, ConstAddrList addrs, const uint64_t* sizes, uint32_t count)
{
    // 不做前置范围查询：与 IsPcieThroughAddr 的降级语义完全重叠（后者自带懒初始化
    // 与"查询失败/未支持返回 false"），前置检查无论成败都不改变最终结果；且用户未
    // 注册 pcie-through 内存时（查询成功但 count=0，按设计永不缓存）前置查询会放大成
    // 每次检测多一次 ioctl。直接逐地址判定即可。
    for (uint32_t i = 0U; i < count; i++) {
        if (DumpMemory::IsPcieThroughAddr(addrs[i], sizes[i], deviceId)) {
            return true;
        }
    }
    if (count != 0U) {
        // 全部地址未命中时留痕一次（检测链降级路径不可静默）：
        // 常见原因是 drv 不支持范围查询（A2A3 形态）或用户未注册 pcie-through 内存。
        IDE_LOGI("pcie through detect: no tensor address hit (devId %u, count %u).", deviceId, count);
    }
    return false;
}

bool PcieThroughDetector::ReportHintMessage(const std::string& opName)
{
    // opName 来源登记簿/异常现场，长度不可控：先截到只可能落在 %s 段的预算内
    // （固定文案 ~160B，512 缓冲给 %s 留 256B），保证 msaicerr 识别契约依赖的固定
    // 文案段永不被截断。
    char truncName[257] = {0};
    (void)memcpy_s(truncName, sizeof(truncName) - 1U, opName.c_str(), std::min(opName.size(), sizeof(truncName) - 1U));
    char msg[512] = {0};
    const int32_t ret = snprintf_s(msg, sizeof(msg), sizeof(msg) - 1U, PCIE_THROUGH_HINT_FORMAT, truncName);
    if (ret < 0) {
        // 格式化失败（securec 参数异常等）：不打零字节空消息，返回 false 由调用方按未检出处理。
        IDE_LOGW("build pcie through hint failed, ret: %d.", ret);
        return false;
    }
    // 另起一条 IDE_LOGE 输出，不改 PrintErrorRegisters 契约格式
    // （kernel_symbol_locator.cpp "不得插入额外字段"注释先例）。
    IDE_LOGE("%s", msg);
    return true;
}

bool PcieThroughDetector::DetectAndReport(
    const rtExceptionInfo& exception, const rtExceptionErrRegInfo_t* errRegInfo, uint32_t coreNum,
    ConstAddrList tensorAddrs, const uint64_t* tensorSizes, uint32_t tensorCount, const char* opName)
{
    try {
        if ((errRegInfo == nullptr) || (coreNum == 0U)) {
            IDE_LOGI("pcie through detect skipped: no err reg info.");
            return false;
        }
        // 先做便宜的错误码判定再做昂贵的地址比对（短路顺序）。
        // 判定 1 错误码：任一核命中内存访问错误位即条件②成立（逐核查表，平台分发经注册表）。
        // 平台实例循环外取一次：未注册平台时 Manager 内部仍会走一次 dsmi 查询+日志，
        // 逐核重复会在多核场景放大该开销（且缓存实例后本就是纯指针读）。
        bool memAccessErr = false;
        const auto* plat = ExceptionDumpManager::Get();
        for (uint32_t i = 0U; i < coreNum; i++) {
            if (IsMemAccessErrorByPlatform(plat, errRegInfo[i].errReg)) {
                memAccessErr = true;
                break;
            }
        }
        if (!memAccessErr) {
            return false; // 条件②不成立——单条件不输出（避免单条件误报）。
        }
        // 判定 2 范围与地址：反查 MISS 时调用方传 tensorCount=0——条件①不成立，
        // 整体不提示（沿用"Not find dump operator"日志口径，由调用侧记录）。
        if (!HasPcieThroughTensor(exception.deviceid, tensorAddrs, tensorSizes, tensorCount)) {
            return false;
        }
        // 双条件闭合后输出（文案组装与打印统一在 ReportHintMessage）。
        return ReportHintMessage(opName == nullptr ? "unknown" : opName);
    } catch (const std::exception& e) {
        // 内部异常降级为"不提示"，但留痕可定界。
        IDE_LOGW("pcie through detect internal exception: %s.", e.what());
        return false;
    } catch (...) {
        IDE_LOGW("pcie through detect internal exception: unknown.");
        return false;
    }
}

} // namespace Adx
