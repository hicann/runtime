/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 版本闸门 + 新算子参数布局 UT（ 桩级断言）：
// 闸门三分支（低版本/恰好门限/获取失败 0、-1）、36B 布局 static_assert 兜底、字段填装。
#include <gtest/gtest.h>
#include <cstring>
#include "dump_op_dispatcher.h"
#include "dump_ability_probe.h"
#include "dump_op_cache.h"
#include "runtime_stub.h"
#include "aicpu_sched/common/aicpu_task_struct.h"

using namespace Adx;

namespace {
// 与老算子参数对照的合法值集合（operator_dumper.cpp:437-438 同式）
constexpr uint32_t OLD_OP_ARG_SIZE = sizeof(aicpu::AicpuParamHead) + (2U * sizeof(uint64_t)); // 36
} // namespace

// 布局契约：36B 定长（编译期已 static_assert，此处运行期再钉一次并对照老算子同为 36）
TEST(DumpOpDispatcherLayoutTest, Test_ParamSize_Contract)
{
    ASSERT_EQ(sizeof(DumpOpParamWithId), 36U);
    ASSERT_EQ(OLD_OP_ARG_SIZE, 36U); // 新老相等，保持老算子 ABI 不变
    ASSERT_EQ(sizeof(aicpu::AicpuParamHead), 20U);
}

// 闸门：判据为"两层能力探测结果"而非 drv 版本号（rt/driver 两包独立发布，版本号
// 不可比；且版本新≠能力可用）。纯函数两分支全覆盖。
TEST(DumpOpDispatcherGateTest, Test_Decide_ByCapability)
{
    EXPECT_EQ(DecideDumpOpMode(true), DumpOpMode::PCIE_THROUGH_NEW_OP); // 两层能力均就绪 → 新算子
    EXPECT_EQ(DecideDumpOpMode(false), DumpOpMode::OLD_OP);             // 任一不就绪 → 老算子
}

// 参数填装：head 三字段与 ioAddrNum=0 契约，taskId 掩码口径同老算子。
TEST(DumpOpDispatcherParamTest, Test_FillParam_HeadContract)
{
    DumpOpParamWithId param{};
    param.headLength = sizeof(DumpOpParamWithId);
    param.headIoAddrNum = 0U;
    param.taskId = 0x12345U & 0xFFFFU; // 16 位平台掩码口径（FillDumpTask 先例）
    param.streamId = 3U;
    param.dumpSwitchAddr = 0x50000000000UL;

    EXPECT_EQ(param.headLength, 36U);
    EXPECT_EQ(param.headIoAddrNum, 0U); // 非 tensor 地址不按 io 语义解引用
    EXPECT_EQ(param.taskId, 0x2345U);   // 低 16 位
    EXPECT_EQ(param.streamId, 3U);
    EXPECT_EQ(param.dumpSwitchAddr, 0x50000000000UL);
}

// 新路径四步之②：登记条目携带 SegRef（新老算子区分字段）——登记后可查。
TEST(DumpOpDispatcherParamTest, Test_Entry_CarriesDispatchContext)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 3U;
    entry.taskId = 42U;
    entry.opName = "GateTest";
    DumpOpCache::Instance().Register(entry);

    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found)); // 拷出语义；键含 deviceId（多卡隔离）
    EXPECT_EQ(found.opName, "GateTest");

    DumpOpCache::Instance().Clear();
}

// 第一层判负后的静默窗口：未注册 host 内存是开 data dump 时的常见稳态，本接口在逐算子
// 下发路径上——没有窗口就是每个算子一次 rtHostGetDevicePointerAddrRange 的 ioctl。
// 断言方式：先让查询返回空（判负），随后把桩改成有非空区间；窗口内的第二次调用仍判负
// 即证明它没有再去查驱动（真查了就会拿到区间、走到第二层探针）。
// devId 取 61，避开其他 suite 已缓存的键（pcie-through 缓存是进程级静态）。
TEST(DumpOpDispatcherParamTest, Test_LayerOneNegative_QuietWindowSkipsRequeries)
{
    constexpr uint32_t DEV_ID = 61U;
    DumpAbilityProbe::ResetCacheForTest();
    DumpAbilityProbe::SetNegativeQuietForTest(60U * 1000U);
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U); // 查询成功但为空：常见稳态
    // 第二层探针全程只应在"窗口过期后重新查询成功"的那一次被调用
    MOCKER_CPP(&DumpAbilityProbe::ProbeAicpuDumpKernelWithId).expects(once()).will(returnValue(false));
    MOCKER(rtGetDevice).stubs().will(invoke([](int32_t* devId) -> rtError_t {
        if (devId != nullptr) {
            *devId = static_cast<int32_t>(DEV_ID);
        }
        return RT_ERROR_NONE;
    }));

    EXPECT_FALSE(DumpAbilityProbe::IsNewDumpPathSupported()); // 首次：查驱动，判负，记下时刻

    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, 0x50000000000UL, 0x60000000000UL);
    EXPECT_FALSE(DumpAbilityProbe::IsNewDumpPathSupported()); // 窗口内：不重查，仍判负

    DumpAbilityProbe::SetNegativeQuietForTest(0U);            // 让窗口立即过期
    EXPECT_FALSE(DumpAbilityProbe::IsNewDumpPathSupported()); // 重查成功 → 进入第二层（探针被调用一次）

    DumpAbilityProbe::SetNegativeQuietForTest(60U * 1000U);
    DumpAbilityProbe::ResetCacheForTest();
    GlobalMockObject::verify(); // 本用例是 TEST 无夹具，桩要自己收，避免泄漏到后续用例
}
