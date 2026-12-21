/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "npu_driver.hpp"

using namespace cce::runtime;

class NpuDriverStubTest : public testing::Test {
protected:
    void TearDown() override { GlobalMockObject::verify(); }
};

TEST_F(NpuDriverStubTest, CreateIpcMemoryPreservesNameAndDoesNotCreateHandle)
{
    NpuDriver driver;
    char name[] = "unchanged";
    uint64_t storage = 0U;
    MOCKER(halShmemCreateHandle).expects(never());

    EXPECT_EQ(driver.CreateIpcMem(&storage, sizeof(storage), name, sizeof(name)), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_STREQ(name, "unchanged");
}

TEST_F(NpuDriverStubTest, IpcMemoryQueriesPreserveAddressAndDeviceId)
{
    NpuDriver driver;
    uint64_t address = 0x1234U;
    uint32_t physicalDeviceId = 7U;
    MOCKER(halShmemOpenHandle).expects(never());
    MOCKER(halShmemInfoGet).expects(never());

    EXPECT_EQ(driver.OpenIpcMem("stub-memory", &address, 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(address, 0x1234U);
    EXPECT_EQ(NpuDriver::GetPhyDevIdByIpcMemName("stub-memory", &physicalDeviceId), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(physicalDeviceId, 7U);
}

TEST_F(NpuDriverStubTest, IpcMemoryQueriesAcceptNullOutputsWithoutCallingHal)
{
    NpuDriver driver;
    MOCKER(halShmemOpenHandle).expects(never());
    MOCKER(halShmemInfoGet).expects(never());

    EXPECT_EQ(driver.OpenIpcMem(nullptr, nullptr, 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::GetPhyDevIdByIpcMemName(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(NpuDriverStubTest, IpcMemoryAttributesAndPidAreRejectedWithoutChangingInput)
{
    NpuDriver driver;
    int32_t pid[] = {123};
    MOCKER(halShmemSetAttribute).expects(never());
    MOCKER(halShmemSetPidHandle).expects(never());

    EXPECT_EQ(driver.SetIpcMemAttr("stub-memory", RT_ATTR_TYPE_MEM_MAP, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(driver.CheckIpcMapRoute("stub-memory", 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(driver.SetIpcMemPid("stub-memory", pid, 1), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pid[0], 123);
}

TEST_F(NpuDriverStubTest, IpcMemoryReleaseDoesNotCloseOrDestroyHandle)
{
    NpuDriver driver;
    MOCKER(halShmemCloseHandle).expects(never());
    MOCKER(halShmemDestroyHandle).expects(never());

    EXPECT_EQ(driver.CloseIpcMem(0x1234U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(driver.DestroyIpcMem("stub-memory"), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(NpuDriverStubTest, DqsQueriesPreserveOutputStructuresAndRejectNullOutputs)
{
    NpuDriver driver;
    DqsQueueInfo queue = {};
    queue.enqueOpAddr = 0x1234U;
    queue.prodqOwAddr = 0x5678U;
    DqsPoolInfo pool = {};
    pool.dataPoolBaseAddr = 0x9abcU;
    pool.allocOpAddr = 0xdef0U;
    MOCKER(halQueueGetDqsQueInfo).expects(never());
    MOCKER(halBuffGetDQSPoolInfoById).expects(never());

    EXPECT_EQ(driver.GetDqsQueInfo(0U, 3U, &queue), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(queue.enqueOpAddr, 0x1234U);
    EXPECT_EQ(queue.prodqOwAddr, 0x5678U);
    EXPECT_EQ(driver.GetDqsMbufPoolInfo(4U, &pool), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(pool.dataPoolBaseAddr, 0x9abcU);
    EXPECT_EQ(pool.allocOpAddr, 0xdef0U);
    EXPECT_EQ(driver.GetDqsQueInfo(0U, 3U, nullptr), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(driver.GetDqsMbufPoolInfo(4U, nullptr), RT_ERROR_DRV_NOT_SUPPORT);
}

TEST_F(NpuDriverStubTest, ProcessSnapshotRejectsBothFlagModesWithoutCallingHal)
{
    MOCKER(halProcessResBackup).expects(never());
    MOCKER(halProcessResRestore).expects(never());

    EXPECT_EQ(NpuDriver::ProcessResBackup(0U), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::ProcessResBackup(1U), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::ProcessResRestore(0U), RT_ERROR_DRV_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::ProcessResRestore(1U), RT_ERROR_DRV_NOT_SUPPORT);
}

TEST_F(NpuDriverStubTest, EschedStubsNotSupport)
{
    rtEschedEventSummary_t evt = {};
    rtEschedEventReply_t ack = {};
    rtEschedInputInfo input = {};
    rtEschedOutputInfo output = {};
    char msg[] = "msg";
    uint32_t grpId = 0U;

    EXPECT_EQ(NpuDriver::EschedSubmitEventSync(0, &evt, &ack), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedAttachDevice(0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedDettachDevice(0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedWaitEvent(0, 0U, 0U, 0, &evt), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedCreateGrp(0, 0U, RT_GRP_TYPE_BIND_DP_CPU), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedSubmitEvent(0, &evt), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedSubscribeEvent(0, 0U, 0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedAckEvent(0, RT_EVENT_RANDOM_KERNEL, 0U, msg, sizeof(msg)), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::EschedCreateGrpEx(0U, 1U, &grpId), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(NpuDriver::DrvEschedManage(0U, 0, 0U, 0U, nullptr), DRV_ERROR_NOT_SUPPORT);
    EXPECT_EQ(
        NpuDriver::EschedQueryInfo(0U, RT_QUERY_TYPE_LOCAL_GRP_ID, &input, &output), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(NpuDriverStubTest, StreamMemPoolFreeSyncNotSupport)
{
    NpuDriver driver;
    int32_t buffer = 0;

    EXPECT_EQ(driver.StreamMemPoolFreeSync(&buffer), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(driver.StreamMemPoolFreeSync(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}
