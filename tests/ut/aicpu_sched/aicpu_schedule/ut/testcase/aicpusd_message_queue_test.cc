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
#include <cstring>
#include <dlfcn.h>
#include <limits>
#include "ascend_hal.h"
#include "type_def.h"
#include "aicpusd_status.h"
#define private public
#include "aicpusd_message_queue.h"
#include "aicpusd_msq_operator_manager.h"
#include "aicpusd_msq_operator_stub.h"
#undef private

using namespace AicpuSchedule;

namespace {
using AicpuScheduleUtStub::DlopenMsqOperatorStub;
using AicpuScheduleUtStub::DlsymMsqOperatorStub;
} // namespace

class AicpusdMessageQueueTest : public testing::Test {
protected:
    virtual void SetUp()
    {
        MOCKER(dlopen).stubs().will(invoke(DlopenMsqOperatorStub));
        MOCKER(dlsym).stubs().will(invoke(DlsymMsqOperatorStub));
        MOCKER(dlclose).stubs().will(returnValue(0));
    }

    virtual void TearDown()
    {
        MsqOperatorManager::Finalize();
        GlobalMockObject::verify();
    }
};

namespace {
uint32_t g_starsRegister[33] = {};

drvError_t halResAddrMapFake(unsigned int devId, struct res_addr_info* res_info, unsigned long* va, unsigned int* len)
{
    *va = reinterpret_cast<uint64_t>(g_starsRegister);
    *len = sizeof(uint32_t) / sizeof(uint8_t);
    return DRV_ERROR_NONE;
}
} // namespace

TEST_F(AicpusdMessageQueueTest, InitMessageQueueSuccess)
{
    MessageQueue::GetInstance();
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    const int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueGetAddrFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(returnValue(DRV_ERROR_BAD_ADDRESS));
    const int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueGetCqeFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(returnValue(DRV_ERROR_BAD_ADDRESS));
    const int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadSuccess)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueHardThreadSuccess)
{
    MessageQueue::GetInstance();
    MessageQueue inst;
    inst.isEnableHardThread_ = true;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadResetStatusFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    MOCKER_CPP(&MessageQueue::ResetMessageQueueStatus).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DRV_ERR));
    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadInitStatusFuncFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    MOCKER_CPP(&MessageQueue::InitMessageQueueStatusReadFunc).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DRV_ERR));
    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadInitDataFuncFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    MOCKER_CPP(&MessageQueue::InitMessageQueueDataReadFunc).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DRV_ERR));
    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadInitRspFuncFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    MOCKER_CPP(&MessageQueue::InitMessageQueueRspFunc).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DRV_ERR));
    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

TEST_F(AicpusdMessageQueueTest, InitMessageQueueForThreadInintCqeFail)
{
    MessageQueue inst;

    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    MOCKER_CPP(&MessageQueue::InitCqeAddr).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DRV_ERR));
    ret = inst.InitMessageQueueForThread(0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DRV_ERR);
}

// TEST_F(AicpusdMessageQueueTest, ReadMsq4StatusSuccess)
// {
//     MessageQueue inst;
//     MsqStatus ret = inst.ReadMsqT1Status();
//     EXPECT_EQ(ret.valid, 0);
// }

TEST_F(AicpusdMessageQueueTest, ReadMsq0DataFail)
{
    MessageQueue inst;
    MsqDatas datas = {};
    const uint32_t msgSize = 0U;
    inst.ReadMsqT0Data(msgSize, datas);
    EXPECT_EQ(datas.data0, 0);
}

TEST_F(AicpusdMessageQueueTest, ReadMsq4DataFail)
{
    MessageQueue inst;
    MsqDatas datas = {};
    const uint32_t msgSize = 0U;
    inst.ReadMsqT1Data(msgSize, datas);
    EXPECT_EQ(datas.data0, 0);
}

TEST_F(AicpusdMessageQueueTest, ReadMsq0DataSuccess)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    EXPECT_EQ(inst.InitMessageQueue(deviceId, aicpuPhyIds), AICPU_SCHEDULE_OK);
    EXPECT_EQ(inst.InitMessageQueueForThread(0), AICPU_SCHEDULE_OK);
    MsqDatas datas = {};
    const uint32_t msgSize = 4U;
    inst.ReadMsqT0Data(msgSize, datas);
    EXPECT_EQ(datas.data0, 0);
}

TEST_F(AicpusdMessageQueueTest, ReadMsq4DataSuccess)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    EXPECT_EQ(inst.InitMessageQueue(deviceId, aicpuPhyIds), AICPU_SCHEDULE_OK);
    EXPECT_EQ(inst.InitMessageQueueForThread(0), AICPU_SCHEDULE_OK);
    MsqDatas datas = {};
    const uint32_t msgSize = 4U;
    inst.ReadMsqT1Data(msgSize, datas);
    EXPECT_EQ(datas.data0, 0);
}

TEST_F(AicpusdMessageQueueTest, WaitMsqInfoOnceFail)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    EXPECT_EQ(inst.InitMessageQueue(deviceId, aicpuPhyIds), AICPU_SCHEDULE_OK);
    EXPECT_EQ(inst.InitMessageQueueForThread(0), AICPU_SCHEDULE_OK);

    MsqDatas datas = {};
    const bool ret1 = MessageQueue::WaitMsqInfoOnce(datas);
    EXPECT_EQ(ret1, false);
}

// TEST_F(AicpusdMessageQueueTest, WaitMsqInfoOnceSuccess)
// {
//     MessageQueue inst;
//     const uint32_t deviceId = 1;
//     const std::vector<uint32_t> aicpuPhyIds = {1,2,3,4};

//     MsqStatus status = {};
//     status.valid = 1;
//     MOCKER_CPP(&MessageQueue::ReadMsqT0Status).stubs().will(returnValue(status));
//     MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
//     const int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
//     EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

//     MsqDatas datas = {};
//     const bool ret1 = MessageQueue::WaitMsqInfoOnce(datas);
//     EXPECT_EQ(ret1, true);
// }

TEST_F(AicpusdMessageQueueTest, SendResponseSuccess)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    const int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(inst.InitMessageQueueForThread(0), AICPU_SCHEDULE_OK);
    inst.SendResponse(1, 1);
    MessageQueue::SendMsqT1Response();
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpusdMessageQueueTest, InitCqeAddrSuccess)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    inst.cqeBaseAddr_ = nullptr;
    ret = inst.InitCqeAddr(3U);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    EXPECT_EQ(PtrToValue(PtrToPtr<uint32_t, void>(inst.cqeAddr_)), 64U);
}

TEST_F(AicpusdMessageQueueTest, InitCqeAddrFail1)
{
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    int32_t ret = inst.InitMessageQueue(deviceId, aicpuPhyIds);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    inst.cqeBaseAddr_ = nullptr;
    ret = inst.InitCqeAddr(5U);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_PARAMETER_NOT_VALID);
}

TEST_F(AicpusdMessageQueueTest, InitCqeAddrLargeThreadIndexPrintFullSize)
{
    MessageQueue inst;
    inst.aicpuPhyIds_ = {1U};

    const size_t threadIndex = static_cast<size_t>(std::numeric_limits<uint32_t>::max()) + 1U;
    const int32_t ret = inst.InitCqeAddr(threadIndex);

    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_PARAMETER_NOT_VALID);
}

namespace {
// 返回"有消息"状态的 msq 实现：msq operator 桩固定返回 valid=0，无法走到 WaitMsqInfoOnce 的读数据分支
class MsqImplWithValidMsg : public MsqImpl {
public:
    int32_t ResetMsqT0Status() const override { return AICPU_SCHEDULE_OK; }
    int32_t ResetMsqT1Status() const override { return AICPU_SCHEDULE_OK; }
    MsqStatus ReadMsqT0Status() const override
    {
        MsqStatus status = {};
        status.valid = 1U;
        status.size = 4U; // 0b100：128bit 消息
        return status;
    }
    MsqStatus ReadMsqT1Status() const override { return ReadMsqT0Status(); }
    void ReadMsqT0Data(const uint32_t msgSize, MsqDatas& datas) const override
    {
        datas = {};
        datas.data0 = static_cast<uint64_t>(msgSize);
    }
    void ReadMsqT1Data(const uint32_t msgSize, MsqDatas& datas) const override { ReadMsqT0Data(msgSize, datas); }
    void SendMsqT0Response() const override {}
    void SendMsqT1Response() const override {}
};
} // namespace

TEST_F(AicpusdMessageQueueTest, WaitMsqInfoOnce_ReadMessageSuccess)
{
    // 状态寄存器 valid=1：覆盖 "Begin to read message queue data" 与 "Finished reading" 两条日志分支
    MessageQueue inst;
    const uint32_t deviceId = 1;
    const std::vector<uint32_t> aicpuPhyIds = {1, 2, 3, 4};
    MOCKER(halResAddrMap).stubs().will(invoke(halResAddrMapFake));
    EXPECT_EQ(inst.InitMessageQueue(deviceId, aicpuPhyIds), AICPU_SCHEDULE_OK);
    EXPECT_EQ(inst.InitMessageQueueForThread(0), AICPU_SCHEDULE_OK);

    const std::shared_ptr<MsqImpl> realImpl = MessageQueue::impl_;
    MessageQueue::impl_ = std::make_shared<MsqImplWithValidMsg>();
    MsqDatas datas = {};
    const bool ret = MessageQueue::WaitMsqInfoOnce(datas);
    MessageQueue::impl_ = realImpl;

    EXPECT_TRUE(ret);
    EXPECT_EQ(datas.data0, 4U);
}
