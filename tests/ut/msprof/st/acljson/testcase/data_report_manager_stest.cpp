/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "data_report_manager.h"
#include "prof_api.h"
#include "prof_common.h"
#include "prof_acl_api.h"
#include <atomic>
#include <thread>

using namespace Cann::Dvvp::Test;

extern "C" int32_t MsprofReportData(uint32_t moduleId, uint32_t type, VOID_PTR data, uint32_t len);

namespace {
std::atomic<uint32_t> g_reportDataCalls{0U};

int32_t CountReportDataCalls(uint32_t moduleId, uint32_t type, VOID_PTR data, uint32_t len)
{
    g_reportDataCalls.fetch_add(1U, std::memory_order_relaxed);
    return 0;
}

MsprofCommandHandle MakeAclSwitchOn()
{
    MsprofCommandHandle cmd = {};
    cmd.profSwitch = PROF_ACL_API;
    cmd.type = 1U;
    return cmd;
}

// 反复上报直到待上报队列排空，返回是否全部成功
bool ReportAllPendingModules()
{
    for (uint32_t round = 0U; round < 10U; ++round) {
        if (DataReportMgr().GetPendingModuleCount() == 0U) {
            return true;
        }
        if (DataReportMgr().SimulateReport() != REPORT_SUCCESS) {
            return false;
        }
    }
    return DataReportMgr().GetPendingModuleCount() == 0U;
}
} // namespace

// 设备模拟线程写 modules_ 与主线程 SimulateReport 快照/清理必须互斥：
// 并发期间每次 SimulateReport 都应成功，生产者结束后待上报队列必须能排空
TEST(DataReportManagerStest, ConcurrentSwitchAndReportDoNotCrash)
{
    constexpr uint32_t loopCount = 200U;
    g_reportDataCalls.store(0U, std::memory_order_relaxed);
    MOCKER(MsprofReportData).stubs().will(invoke(CountReportDataCalls));

    MsprofCommandHandle cmd = MakeAclSwitchOn();
    std::atomic<bool> producerDone{false};
    std::atomic<uint32_t> enqueued{0U};
    std::thread producer([&cmd, &producerDone, &enqueued, loopCount]() -> void {
        for (uint32_t i = 0U; i < loopCount; ++i) {
            if (DataReportMgr().ProcessAclSwitch(&cmd, sizeof(cmd)) == REPORT_SUCCESS) {
                enqueued.fetch_add(1U, std::memory_order_relaxed);
            }
        }
        producerDone.store(true, std::memory_order_release);
    });

    bool allReportsSucceeded = true;
    while (!producerDone.load(std::memory_order_acquire)) {
        // 不能在 join 前用 ASSERT_*：失败提前 return 会让 joinable 的 std::thread 析构时 terminate
        if (DataReportMgr().SimulateReport() != REPORT_SUCCESS) {
            allReportsSucceeded = false;
            break;
        }
    }
    producer.join();

    // 生产者结束后收尾，确保最后一次 emplace_back 也被上报，且队列最终排空
    const bool drained = ReportAllPendingModules();

    GlobalMockObject::verify();
    GlobalMockObject::reset();
    EXPECT_TRUE(allReportsSucceeded);
    EXPECT_TRUE(drained);
    EXPECT_EQ(0U, DataReportMgr().GetPendingModuleCount());
    EXPECT_EQ(loopCount, enqueued.load(std::memory_order_relaxed));
    // reports_ 以 moduleId 为 key 去重，同一模块多次入队只上报一次，调用次数不等于入队次数
    EXPECT_GT(g_reportDataCalls.load(std::memory_order_relaxed), 0U);
}

// 上报失败时模块必须留在 modules_ 中，下一次 SimulateReport 能重试并成功
TEST(DataReportManagerStest, FailedModulesAreRetriedOnNextSimulate)
{
    // 单例跨用例共享：先关掉 msprofTx_ 避免每次 SimulateReport 再插入 MsprofTx 模块，
    // 再把前序用例可能残留的待上报模块清空
    DataReportMgr().SetMsprofTx(false);
    MOCKER(MsprofReportData).stubs().will(returnValue(0));
    ASSERT_EQ(REPORT_SUCCESS, DataReportMgr().SimulateReport());
    GlobalMockObject::reset();

    MsprofCommandHandle cmd = MakeAclSwitchOn();
    ASSERT_EQ(REPORT_SUCCESS, DataReportMgr().ProcessAclSwitch(&cmd, sizeof(cmd)));

    MOCKER(MsprofReportData).stubs().will(returnValue(-1));
    ASSERT_EQ(REPORT_FAILED, DataReportMgr().SimulateReport());
    GlobalMockObject::verify();
    GlobalMockObject::reset();

    // 第二次必须还能拿到同一个模块并上报成功，否则说明失败项在第一次时已丢失
    MOCKER(MsprofReportData).stubs().will(returnValue(0));
    ASSERT_EQ(REPORT_SUCCESS, DataReportMgr().SimulateReport());
    GlobalMockObject::verify();
    GlobalMockObject::reset();

    // 第三次应无待上报模块，MsprofReportData 不再被调用
    MOCKER(MsprofReportData).expects(never());
    ASSERT_EQ(REPORT_SUCCESS, DataReportMgr().SimulateReport());
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}
