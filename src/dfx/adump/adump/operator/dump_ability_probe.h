/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_OPERATOR_DUMP_ABILITY_PROBE_H
#define ADUMP_OPERATOR_DUMP_ABILITY_PROBE_H

#include <cstdint>
#include "runtime/rt.h"

namespace Adx {

// 新链路（DumpDataInfoWithId）能力探测。两层能力都可用才算支持：
//   ① host <-> drv  ：pcie through 地址区间查询可用 —— 决定判向（H2H/D2H）是否正确
//                      （查询不可用时判向恒 false，pcie through tensor 会走 D2H 并在 107000 后零填充）
//   ② host <-> aicpu：tsKernel:DumpDataInfoWithId 已注册 —— 决定新算子能否下发执行
//                      （未注册时下发会异步失败，污染用户流）
// 判据：不用 rt/driver 两包版本号——两包独立发布，版本号不可比；
// 且"版本够新"不等于"能力可用"，故改为能力探测。任一层不成立即交回老算子。
//
// 缓存：进程级三态（未探测/支持/不支持）。只有第一次真正探测，后续仅一次 atomic 读；
// 固件在一个进程生命周期内不会变化，故结论可长期缓存。唯一重试场景是"探测动作本身失败"
// （可能是 device/context 尚未就绪），最多重试 MAX_PROBE_FAIL_TIMES 次后按不支持定值。
class DumpAbilityProbe {
public:
    // aicpu 侧能力探测结果
    struct ProbeResult {
        uint32_t queryResult{0xFFFFFFFFU}; // aicpu 原始返回：0=已注册；21001=未注册
        rtError_t probeRet{RT_ERROR_NONE}; // 探测动作本身是否成功
    };

    // 新链路是否可用（OperatorDumper 的闸门调用此接口）。命中缓存时仅一次 atomic read。
    static bool IsNewDumpPathSupported();

    // 探测结论是否已缓存。未缓存时 IsNewDumpPathSupported() 会真的在临时流上下发探针
    // kernel——这会更新调用线程的 last task id，调用方若要按 last task id 取任务键，
    // 必须在探测之前取。
    static bool IsProbeCached();

    // 探测 aicpu 侧是否已注册 DumpDataInfoWithId。
    // 返回 true  ：拿到确定结论，result.queryResult 有效（0=已注册，其余=未注册）
    // 返回 false ：探测动作失败（内存分配/下发/同步出错），结论不可用，调用方可重试
    // 独立暴露以便 UT 注入 rt 桩。
    static bool ProbeAicpuDumpKernelWithId(uint32_t deviceId, ProbeResult& result);

    // 仅 UT 使用：清空进程级缓存，使下一次 IsNewDumpPathSupported 重新探测。生产路径不调用。
    static void ResetCacheForTest();

    // 仅 UT 使用：改写第一层判负后的静默窗口长度（验证窗口过期后重新查询驱动）。生产路径不调用。
    static void SetNegativeQuietForTest(uint64_t quietMs);
};

} // namespace Adx
#endif // ADUMP_OPERATOR_DUMP_ABILITY_PROBE_H
