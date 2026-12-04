/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// pcie through 异常检测 UT：8 组合断言——
// {tensor 地址命中 pcie through × 不命中} × {errCode 内存访问类 × 其他} × {dump 开 × 关}
// （dump 开关维度不入判定——门控前执行，本表以同一函数签名直接覆盖判定面；
//   开关维度的链路级验证由 exception_dumper UT/ST 真机覆盖）。
#include <gtest/gtest.h>
#include <array>
#include <cstdint>
#include <string>
#include "mockcpp/mockcpp.hpp"
#include <securec.h>
#include "adump_dsmi.h"
#include "acc_error_info.h"
#include "pcie_through_detector.h"
#include "dump_memory.h"
#include "adump_platform_manager.h"
#include "runtime_stub.h"

using namespace Adx;

namespace {
constexpr uintptr_t RANGE_START = 0x50000000000UL;
constexpr uintptr_t RANGE_END = 0x60000000000UL;
// devId 取 20（避开 0/7/9/10/11）：0 被更早 suite 懒初始化记忆为空缓存；
// 9/10/11 是 dump_memory UT 的基址与失败记忆键（9+1、9+2），7 是本文件 Degrade 用例
// 的未缓存键——撞号会读到别的 suite 写入的"失败记忆"（跨 suite 状态泄漏）。
constexpr uint32_t DEV_ID = 20U;
// 错误码位值
constexpr uint32_t V100_AIC0_BIT = 23U; // a2a3 AIC_ERROR_0.mte_biu_rdwr_resp
constexpr uint32_t V100_AIC2_BIT = 15U; // a2a3 AIC_ERROR_2.ccu_bus_err（位名表 reserved_ccu_bus_err）
constexpr uint32_t V200_MTE0_BIT = 31U; // a5a6 MTE_ERROR_T0_0.mte_biu_rdwr_resp_t0
constexpr uint32_t V200_VEC0_BIT = 14U; // a5a6 VEC_ERROR_T0_0.vec_err_biu_resp_err_t0

rtExceptionInfo MakeException()
{
    rtExceptionInfo exception{};
    exception.deviceid = DEV_ID;
    exception.streamid = 1U;
    exception.taskid = 2U;
    return exception;
}

rtExceptionErrRegInfo_t MakeErrReg(const uint32_t (&regs)[RT_ERR_REG_NUMS])
{
    rtExceptionErrRegInfo_t info{};
    info.coreId = 0U;
    (void)memcpy_s(info.errReg, sizeof(info.errReg), regs, sizeof(regs));
    return info;
}

// outBound 绑定的是变量的引用而非当时值——mock 实际触发在被测函数体内，
// 此时 helper 栈帧已销毁（悬垂引用读垃圾平台值）。改 static 使变量存活到测试进程结束
// （bot 建议方案；仓内 57 处同类用法均把变量声明在 TEST_F 体内，本处是唯一藏在 helper 里的）。
void MockPlatformV100()
{
    static uint32_t type = static_cast<uint32_t>(PlatformType::CHIP_CLOUD_V2);
    MOCKER_CPP(&AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(type)).will(returnValue(true));
}

void MockPlatformV200()
{
    static uint32_t type = static_cast<uint32_t>(PlatformType::CHIP_CLOUD_V4);
    MOCKER_CPP(&AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(type)).will(returnValue(true));
}
} // namespace

class PcieThroughDetectorUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        // 平台注册表缓存每用例复位：检测经 Manager::Get 按当前 mock 平台重取实例
        ResetAllPlatformManagers();
        SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, RANGE_START, RANGE_END);
        // 缓存键与当前线程 context 设备须对齐，否则查询守卫不放行、建表落空
        SetStubDeviceId(static_cast<int32_t>(DEV_ID));
        // 建立范围缓存（进程级静态，首个用例后只读——各用例重复调用验证幂等）
        const std::vector<PcieThroughAddrRange>* ranges = nullptr;
        (void)DumpMemory::GetPcieThroughAddrRanges(DEV_ID, ranges);
    }
    virtual void TearDown()
    {
        SetStubDeviceId(0); // 还原桩设备号，避免污染同线程后续用例
        GlobalMockObject::verify();
        ResetAllPlatformManagers();
    }
};

// ---- V100（a2a3）错误码判定面：TC1（命中提示）----

// 组合 1：地址命中 + 错误码命中（a2a3 AIC_ERROR_0 bit23）→ 输出提示。
TEST_F(PcieThroughDetectorUtest, Test_V100_AddrHit_MemAccessHit_Report)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << V100_AIC0_BIT;
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_TRUE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// 组合 2：地址不命中 + 错误码命中 → 不提示（单条件不输出，反例）。
TEST_F(PcieThroughDetectorUtest, Test_V100_AddrMiss_MemAccessHit_NoReport)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << V100_AIC0_BIT;
    auto errReg = MakeErrReg(regs);
    static uint32_t normalMem = 0U;
    const void* addrs[1] = {&normalMem};
    const uint64_t sizes[1] = {sizeof(normalMem)};
    const rtExceptionInfo exception = MakeException();
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// 组合 3：地址命中 + 错误码不命中（普通计算错误位）→ 不提示（反例）。
TEST_F(PcieThroughDetectorUtest, Test_V100_AddrHit_MemAccessMiss_NoReport)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << 9U; // 其他位（ccu_neg_sqrt 等）
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// 组合 4：双不命中 → 不提示。
TEST_F(PcieThroughDetectorUtest, Test_V100_AddrMiss_MemAccessMiss_NoReport)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    auto errReg = MakeErrReg(regs);
    static uint32_t normalMem = 0U;
    const void* addrs[1] = {&normalMem};
    const uint64_t sizes[1] = {sizeof(normalMem)};
    const rtExceptionInfo exception = MakeException();
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// ---- a2a3 第二位：AIC_ERROR_2 bit15（ccu_bus_err）独立命中也提示 ----
TEST_F(PcieThroughDetectorUtest, Test_V100_AicErr2Bit_Report)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_2] = 1U << V100_AIC2_BIT;
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_TRUE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// ---- V200（a5a6）两位：MTE bit31 / VEC bit14 ----
TEST_F(PcieThroughDetectorUtest, Test_V200_MteBit_Report)
{
    MockPlatformV200();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V200_MTE_ERROR_T0_0] = 1U << V200_MTE0_BIT;
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_TRUE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

TEST_F(PcieThroughDetectorUtest, Test_V200_VecBit_Report)
{
    MockPlatformV200();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V200_VEC_ERROR_T0_0] = 1U << V200_VEC0_BIT;
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_TRUE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// ---- 防御面：空指针/空核/空 tensor/反查 MISS（tensorCount=0）一律不提示 ----
TEST_F(PcieThroughDetectorUtest, Test_Defensive_NullErrReg_NoReport)
{
    MockPlatformV100();
    const rtExceptionInfo exception = MakeException();
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, nullptr, 0U, nullptr, nullptr, 0U, "TestOp"));
}

TEST_F(PcieThroughDetectorUtest, Test_Defensive_ReverseLookupMiss_NoReport)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << V100_AIC0_BIT;
    auto errReg = MakeErrReg(regs);
    const rtExceptionInfo exception = MakeException();
    // 反查 MISS：无 tensor 地址可用（调用方传空列表）——条件①不成立
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, nullptr, nullptr, 0U, "TestOp"));
}

// ---- 降级面：范围查询不支持——不提示 ----
// 无前置范围查询时的降级语义：未缓存 devId + 查询失败会走**并集兜底**
// （保守判向，宁可误判 pcie-through 也不漏判）——若本设备地址恰好命中其他已缓存
// 设备的区间（SetUp 已为 devId 20 缓存 RANGE_START..RANGE_END），仍会提示。
// 故"查询不支持不提示"的成立条件是地址不落在任何已缓存区间：取缓存区间之外的地址。
TEST_F(PcieThroughDetectorUtest, Test_Degrade_RangeQueryNotSupport_NoReport)
{
    MockPlatformV100();
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << V100_AIC0_BIT;
    auto errReg = MakeErrReg(regs);
    // 用一个尚未建缓存的 devId 触发失败路径
    SetStubPcieThroughAddrRange(static_cast<rtError_t>(-1), 0U, 0U, 0U);
    // 不落在任何已缓存区间（并集兜底也不命中）：已知缓存键的全集——
    // devId 9/20/31: [0x50000000000, 0x60000000000)；devId 32: [0x70000000000, 0x71000000000)
    // （见 dump_memory_pcie_through_utest 的 PerDeviceIsolation 用例），取 0x8T 段避让全部。
    constexpr uintptr_t OUT_OF_RANGE = 0x80000000000UL;
    const void* addrs[1] = {reinterpret_cast<const void*>(OUT_OF_RANGE)};
    const uint64_t sizes[1] = {0x100UL};
    rtExceptionInfo exception = MakeException();
    exception.deviceid = 7U; // 独立 devId，未缓存
    // 与 exception 设备号对齐，走的仍是"查询失败"路径（而非守卫拦截）
    SetStubDeviceId(7);
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}

// ---- 平台类型获取失败：无法选表，不提示 ----
TEST_F(PcieThroughDetectorUtest, Test_Degrade_PlatformTypeFail_NoReport)
{
    MOCKER_CPP(&AdumpDsmi::DrvGetPlatformType).stubs().will(returnValue(false));
    uint32_t regs[RT_ERR_REG_NUMS] = {0U};
    regs[RT_V100_AIC_ERR_0] = 1U << V100_AIC0_BIT;
    auto errReg = MakeErrReg(regs);
    const void* addrs[1] = {reinterpret_cast<const void*>(RANGE_START + 0x100UL)};
    const uint64_t sizes[1] = {0x100UL};
    const rtExceptionInfo exception = MakeException();
    EXPECT_FALSE(PcieThroughDetector::DetectAndReport(exception, &errReg, 1U, addrs, sizes, 1U, "TestOp"));
}
