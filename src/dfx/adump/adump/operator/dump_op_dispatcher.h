/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_OPERATOR_DUMP_OP_DISPATCHER_H
#define ADUMP_OPERATOR_DUMP_OP_DISPATCHER_H

#include "adump_pub.h"
#include "dump_tensor.h"

namespace Adx {

// 下发侧改造：新老算子能力闸门。
// 判据：**不用版本号**——rt 包与 driver 包独立发布，版本号不可比；改由 DumpAbilityProbe
// 做两层能力探测，结果直接作为入参：
//   ① host↔drv    ：pcie through 地址区间查询可用（判向 H2H/D2H 正确）
//   ② host↔aicpu  ：tsKernel:DumpDataInfoWithId 已注册（新算子可下发执行）
// 任一不成立即走老算子，两类包的新旧四组合均可正确降级。

// 下发算子模式
enum class DumpOpMode : int32_t {
    OLD_OP = 0,          // 老算子 DumpDataInfo：老路原样（proto 随发，host 无 登记/反查）
    PCIE_THROUGH_NEW_OP, // 新算子 DumpDataInfoWithId：36B 参数 + 登记/反查 + host 反查链路
};

// 能力闸门：两层能力均探测可用才走新算子，否则一律走老算子。
// 纯函数（布尔入参），UT 可全分支断言；调用方 OperatorDumper::TryLaunchDumpKernelWithId
// 以此决定走新路径四步（①判桶→②登记/反查→③参数池领格填 36B→④launch 新算子）还是老路原样。
inline DumpOpMode DecideDumpOpMode(bool newPathSupported)
{
    return newPathSupported ? DumpOpMode::PCIE_THROUGH_NEW_OP : DumpOpMode::OLD_OP;
}

// 新 dump 算子名（落 libadump.so，延续老算子 DumpDataInfo 命名族）。
// 老算子名对照：operator_dumper.cpp:25 constexpr char DUMP_KERNAL_OP_NAME[] = "DumpDataInfo"。
constexpr char DUMP_KERNAL_OP_NAME_WITH_ID[] = "DumpDataInfoWithId";

// 新算子 36B 参数布局。
// 与老算子参数同为 36B（评审争议 2 源码核实：老 = head 20B + 2×u64 16B）——优化点在定长+池化（参数内存池），
// 不在"更小"。解析侧：老算子两个 u64（protoAddr/protoLen）换成三字段直读。
#pragma pack(push, 1)
struct DumpOpParamWithId {
    uint32_t headLength;      // AicpuParamHead.length = 36
    uint32_t headIoAddrNum;   // AicpuParamHead.ioAddrNum = 0
    uint32_t headExtInfoLen;  // AicpuParamHead.extInfoLength = 0
    uint64_t headExtInfoAddr; // AicpuParamHead.extInfoAddr = 0
    uint32_t taskId;          // 16 位平台取低 16 位（老算子同口径，FillDumpTask 先例）
    uint32_t streamId;        // A5 host 填真实值；A2A3 aicpu 侧归一填 65535
    uint64_t dumpSwitchAddr; // device 内存地址（复用现有 g_devMemDumpSwitch），算子第 1 步查开关读它
};
#pragma pack(pop)
static_assert(sizeof(DumpOpParamWithId) == 36U, "DumpOpParamWithId must be exactly 36 bytes");

} // namespace Adx
#endif // ADUMP_OPERATOR_DUMP_OP_DISPATCHER_H
