/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 拷贝方向工具 UT（ /  共用）：
// 覆盖 TC5-7 的桩级断言——范围查询三分支（成功缓存/失败记忆/不支持降级）与区间判定。
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#include "dump_memory.h"
#include "runtime_stub.h"

using namespace Adx;

namespace {
// 测试用区间：0x40000000000 ~ 0x80000000000 内取一段，避开常见小地址误命中。
constexpr uintptr_t RANGE_START = 0x50000000000UL;
constexpr uintptr_t RANGE_END = 0x60000000000UL;
// devId 基址取 9：避开 0（全量跑序更早的 suite 懒初始化已把 key 0 记忆为空缓存）、
// 11/20（detector UT 的 Degrade 键 7 与基址 20）——撞号读到别 suite 的污染缓存
// （防懒初始化引入的跨 suite 状态泄漏）。
constexpr uint32_t DEV_ID = 9U;
} // namespace

class DumpMemoryPcieThroughUtest : public testing::Test {
protected:
    // 缓存是进程级静态（首次查询后只读），跨用例共享即验证缓存语义本身；
    // 各用例按需设置桩返回值。查询失败记忆同样进缓存（空列表）。
    virtual void SetUp()
    {
        SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U);
        // 查询按当前线程 context 所属设备执行，缓存按调用方 devId 分表——本 suite 以
        // DEV_ID 为基准键，桩设备号须与之对齐，否则守卫会判定"不对齐"而不建表。
        SetStubDeviceId(static_cast<int32_t>(DEV_ID));
    }
    virtual void TearDown()
    {
        SetStubDeviceId(0); // 还原，避免污染同线程后续用例
        GlobalMockObject::verify();
    }
};

// 分支 1：两段式查询成功——先 count 后 range，区间入缓存，后续判定命中。
TEST_F(DumpMemoryPcieThroughUtest, Test_GetPcieThroughAddrRanges_Success)
{
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    EXPECT_TRUE(DumpMemory::GetPcieThroughAddrRanges(DEV_ID, ranges));
    ASSERT_TRUE(ranges != nullptr);
    ASSERT_EQ(ranges->size(), 1U);
    EXPECT_EQ((*ranges)[0].startAddr, RANGE_START);
    EXPECT_EQ((*ranges)[0].endAddr, RANGE_END);
}

// 分支 2：count 阶段失败（A2A3 调用即 NOT_SUPPORT 语义）——返回 false，调用方走降级。
// 注意：缓存按 devId 进程级共享——用未缓存过的 devId 验证首查失败路径（缓存了失败
// 之后同 devId 也返回 false，但那条路径由 Degrade 用例覆盖）。
TEST_F(DumpMemoryPcieThroughUtest, Test_GetPcieThroughAddrRanges_QueryNotSupport)
{
    SetStubPcieThroughAddrRange(static_cast<rtError_t>(-1), 0U, 0U, 0U);
    SetStubDeviceId(static_cast<int32_t>(DEV_ID + 2U)); // 对本用例的缓存键对齐设备号
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    EXPECT_FALSE(DumpMemory::GetPcieThroughAddrRanges(DEV_ID + 2U, ranges));
    EXPECT_TRUE(ranges == nullptr);
}

// 分支 3：count 为 0（无 pcie through 映射）——同失败处理（空缓存）。
TEST_F(DumpMemoryPcieThroughUtest, Test_GetPcieThroughAddrRanges_EmptyCount)
{
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U);
    SetStubDeviceId(static_cast<int32_t>(DEV_ID + 1U)); // 对本用例的缓存键对齐设备号
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    EXPECT_FALSE(DumpMemory::GetPcieThroughAddrRanges(DEV_ID + 1U, ranges));
    EXPECT_TRUE(ranges == nullptr);
}

// 空结论不缓存：同一设备先查不到、随后用户注册了 host 内存，下一次查询必须立刻生效。
// 这是"日志节流"修复的边界——节流只压日志、绝不压查询，否则新链路会晚启用
// （用户先 SetDumpConfig 再 aclrtHostRegister 是正常时序）。
TEST_F(DumpMemoryPcieThroughUtest, Test_GetPcieThroughAddrRanges_EmptyThenRegistered_TakesEffectImmediately)
{
    constexpr uint32_t devId = 45U; // 未被其他用例占用的缓存键
    constexpr uintptr_t REG_START = 0x7A000000000UL;
    constexpr uintptr_t REG_END = 0x7B000000000UL;
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;

    // 尚未注册：查得到但区间为空 → false，且不落缓存
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U);
    EXPECT_FALSE(DumpMemory::GetPcieThroughAddrRanges(devId, ranges));

    // 用户随后注册：同一设备再次查询必须立刻命中，不能等节流窗口过去
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, REG_START, REG_END);
    EXPECT_TRUE(DumpMemory::GetPcieThroughAddrRanges(devId, ranges));
    ASSERT_TRUE(ranges != nullptr);
    ASSERT_EQ(ranges->size(), 1U);
    EXPECT_EQ((*ranges)[0].startAddr, REG_START);
    EXPECT_EQ((*ranges)[0].endAddr, REG_END);
}

// 区间判定：命中——地址在区间内。
TEST_F(DumpMemoryPcieThroughUtest, Test_IsPcieThroughAddr_Hit)
{
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    (void)DumpMemory::GetPcieThroughAddrRanges(DEV_ID, ranges); // 建缓存
    EXPECT_TRUE(DumpMemory::IsPcieThroughAddr(
        reinterpret_cast<const void*>(RANGE_START + 0x1000UL), 0x1000UL, PCIE_THROUGH_ANY_DEVICE));
}

// 区间判定：未命中——普通 host/device 小地址不误伤（零回归基础）。
TEST_F(DumpMemoryPcieThroughUtest, Test_IsPcieThroughAddr_Miss)
{
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    (void)DumpMemory::GetPcieThroughAddrRanges(DEV_ID, ranges);
    static uint32_t normalMem = 0U; // 栈上小地址
    EXPECT_FALSE(DumpMemory::IsPcieThroughAddr(&normalMem, sizeof(normalMem), PCIE_THROUGH_ANY_DEVICE));
}

// 区间判定：跨界相交——[addr, addr+size) 与区间端点重叠即命中（含 size 边界）。
TEST_F(DumpMemoryPcieThroughUtest, Test_IsPcieThroughAddr_Straddle)
{
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    (void)DumpMemory::GetPcieThroughAddrRanges(DEV_ID, ranges);
    // 起点在区间外、终点跨入区间
    EXPECT_TRUE(DumpMemory::IsPcieThroughAddr(
        reinterpret_cast<const void*>(RANGE_START - 0x100UL), 0x200UL, PCIE_THROUGH_ANY_DEVICE));
    // 紧贴区间起点前一字节：不重叠
    EXPECT_FALSE(DumpMemory::IsPcieThroughAddr(
        reinterpret_cast<const void*>(RANGE_START - 0x100UL), 0x100UL, PCIE_THROUGH_ANY_DEVICE));
}

// 空输入与未建缓存：一律 false（调用方零风险）。
TEST_F(DumpMemoryPcieThroughUtest, Test_IsPcieThroughAddr_NullOrNoCache)
{
    EXPECT_FALSE(DumpMemory::IsPcieThroughAddr(nullptr, 0x100UL, PCIE_THROUGH_ANY_DEVICE));
    EXPECT_FALSE(DumpMemory::IsPcieThroughAddr(reinterpret_cast<const void*>(0x10UL), 0UL, PCIE_THROUGH_ANY_DEVICE));
}

// 多卡分表判定：指定 devId 只查该设备缓存区间，其他设备的地址不误报。
// 设备 A 缓存 [RANGE_START, RANGE_END)；设备 B 缓存一段与 A 不相交区间。
// 断言：devId 重载下 A 区间地址在 B 上判 false、B 区间地址在 A 上判 false。
TEST_F(DumpMemoryPcieThroughUtest, Test_IsPcieThroughAddr_PerDeviceIsolation)
{
    constexpr uint32_t devA = 31U; // 未被其他 suite 占用的缓存键
    constexpr uint32_t devB = 32U;
    constexpr uintptr_t RANGE_B_START = 0x70000000000UL;
    constexpr uintptr_t RANGE_B_END = 0x71000000000UL;
    // 预热 A：桩返回 A 区间（桩设备号按 A/B 交替对齐各自缓存键，守卫才放行查询）
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
    SetStubDeviceId(static_cast<int32_t>(devA));
    const std::vector<PcieThroughAddrRange>* rangesA = nullptr;
    (void)DumpMemory::GetPcieThroughAddrRanges(devA, rangesA);
    // 预热 B：桩返回 B 区间
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_B_START, RANGE_B_END);
    SetStubDeviceId(static_cast<int32_t>(devB));
    const std::vector<PcieThroughAddrRange>* rangesB = nullptr;
    (void)DumpMemory::GetPcieThroughAddrRanges(devB, rangesB);

    // A 区间内的地址：按 A 判命中（正路）
    EXPECT_TRUE(DumpMemory::IsPcieThroughAddr(reinterpret_cast<const void*>(RANGE_START + 0x1000UL), 0x1000UL, devA));
    // A 区间地址按 B 判：不命中（分表隔离，修复前并集会误报 true）
    EXPECT_FALSE(DumpMemory::IsPcieThroughAddr(reinterpret_cast<const void*>(RANGE_START + 0x1000UL), 0x1000UL, devB));
    // B 区间地址按 A 判：不命中
    EXPECT_FALSE(
        DumpMemory::IsPcieThroughAddr(reinterpret_cast<const void*>(RANGE_B_START + 0x1000UL), 0x1000UL, devA));
    // B 区间地址按 B 判：命中
    EXPECT_TRUE(DumpMemory::IsPcieThroughAddr(reinterpret_cast<const void*>(RANGE_B_START + 0x1000UL), 0x1000UL, devB));
}

// 缓存键与查询设备不对齐：不得把当前 context 设备的区间记到调用方键下（多卡判向错乱根因）。
// 不对齐时 Get 返回 false（探测走老链路），对齐后同一键可正常建表。
TEST_F(DumpMemoryPcieThroughUtest, Test_QueryDeviceMismatch_NotCachedUnderWrongKey)
{
    constexpr uint32_t devKey = 41U;
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);

    // 当前线程 context 在别的卡上
    SetStubDeviceId(2);
    const std::vector<PcieThroughAddrRange>* ranges = nullptr;
    EXPECT_FALSE(DumpMemory::GetPcieThroughAddrRanges(devKey, ranges)); // 不查、不缓存
    EXPECT_TRUE(ranges == nullptr);
    // 也不会因为"没缓存"退化成误判：任一设备键都查不到这张表
    SetStubDeviceId(static_cast<int32_t>(devKey));
    EXPECT_TRUE(DumpMemory::GetPcieThroughAddrRanges(devKey, ranges));
    SetStubDeviceId(0);
}
