/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_EXCEPTION_PCIE_THROUGH_DETECTOR_H
#define ADUMP_EXCEPTION_PCIE_THROUGH_DETECTOR_H

#include <cstdint>
#include <string>
#include "runtime/rt.h"

namespace Adx {
// G.FMT.14 与 clang-format 对 'const void* const*' 写法口径冲突，typedef 消歧：
// 指向"const void 数组"的只读指针列表，语义等价 const void* const*。
using ConstAddrList = const void* const*;

// pcie through 异常检测：aicore err 异常回调内（不依赖 dump 开关）双条件判定
//   条件①：出错算子的任一 tensor 地址命中 pcie through 区间（判向 尺子）
//   条件②：任一核 errReg 命中内存访问错误位
// 双命中输出固定提示语（跨仓识别契约，字面值不得改动）。
// 设计纪律：回调线程内同步执行，一切内部异常静默 return false——
// 检测失败的最坏后果是"没有提示"，绝不影响异常处理本身。
class PcieThroughDetector {
public:
    // 在 DumpException 门控之前调用（不查任何 dump 状态）。
    // exception: 回调传入的异常信息（三元组+expandInfo）
    // errRegInfo/coreNum: 逐核错误寄存器（ExceptionInfoCommon::GetExceptionRegInfo 现有封装获取）
    // tensorAddrs/tensorSizes/tensorCount: 反查登记簿（FindExceptionOperator）所得算子各 tensor
    //   的地址与大小；反查 MISS 时传 tensorCount=0（条件①不成立，整体不提示）
    // opName: 算子名（提示语占位）；空指针时以 "unknown" 兜底
    // 返回值仅为内部统计/测试用，不影响调用方流程。
    static bool DetectAndReport(
        const rtExceptionInfo& exception, const rtExceptionErrRegInfo_t* errRegInfo, uint32_t coreNum,
        ConstAddrList tensorAddrs, const uint64_t* tensorSizes, uint32_t tensorCount, const char* opName);

private:
    // 错误码位查表：a2a3 = AIC_ERROR_0(0x700).mte_biu_rdwr_resp bit23 + AIC_ERROR_2(0x760).ccu_bus_err bit15；
    // a5a6 = MTE_ERROR_T0_0(0x6700).mte_biu_rdwr_resp_t0 bit31 + VEC_ERROR_T0_0(0x7700).vec_err_biu_resp_err_t0 bit14。
    // 平台分发经 dsmi 平台类型（CHIP_CLOUD_V2 系 vs CHIP_CLOUD_V3/V4/V5 系）。
    static bool IsMemAccessError(uint32_t coreId, const uint32_t (&errReg)[RT_ERR_REG_NUMS]);
    static bool IsMemAccessErrorV100(const uint32_t (&errReg)[RT_ERR_REG_NUMS]);
    static bool IsMemAccessErrorV200(const uint32_t (&errReg)[RT_ERR_REG_NUMS]);
    // 按已知平台值查表（纯判定，无 dsmi 调用——平台查询由调用方在循环外做一次）。
    // 白名单：CloudV2 走 V100 表、CloudV3/V4/V5/V6 走 V200 表，其余平台一律不判。
    static bool IsMemAccessErrorByPlatform(uint32_t platformType, const uint32_t (&errReg)[RT_ERR_REG_NUMS]);
    // 条件①：反查登记簿取 tensor 地址比对（复用现状 FindExceptionOperator 的地址来源——
    // 由调用方查得 DumpOperator 后取其输入/输出/工作区 tensor 地址，此处仅判定）。
    static bool HasPcieThroughTensor(uint32_t deviceId, ConstAddrList addrs, const uint64_t* sizes, uint32_t count);
    // 提示语组装并输出：文案前缀对齐现有 aic error 日志模板，<opName> 为算子名占位
    // （字面值为跨仓识别契约，按定稿字面输出）；拼装失败（空串）不打零字节空消息
    // 返回 false，成功输出返回 true。
    static bool ReportHintMessage(const std::string& opName);
};

} // namespace Adx
#endif // ADUMP_EXCEPTION_PCIE_THROUGH_DETECTOR_H
